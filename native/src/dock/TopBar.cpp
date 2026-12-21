#include "dock/CompanionClock.h"
#include "custom/MaximizedArea.h"
#include "dock/TopBar.h"
#include "system/WindowsUpdate.h"
#include "ui/GlassMenu.h"
#include "dock/MediaDrop.h"
#include "dock/LiveActivityDrop.h"
#include "dock/DexLayout.h"
#include "ui/Loc.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include "ui/DockLook.h"
#include <cwchar>
#include <thread>

#include "core/Json.h"
#include "core/RustCore.h"
#include "core/ThreadLocal.h"
#include "gfx/FrameClock.h"
#include "launcher/LauncherPanel.h"
#include "shell/Pins.h"
#include "system/AudioWatcher.h"
#include "system/Brightness.h"
#include "ui/ArtworkPalette.h"
#include "ui/BatteryPill.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/MediaCard.h"
#include "ui/Style.h"

namespace otb {

namespace {

float ClockSize() { return style::dexStyle && style::Version() != 95 ? 14.f : 11.5f; }
float DateSize() { return style::dexStyle && style::Version() != 95 ? 12.5f : 11.5f; }
constexpr UINT_PTR kClockTimer = 1, kLanguageTimer = 2, kWifiTimer = 3, kInkTimer = 4;
constexpr UINT kInkMessage = WM_APP + 150, kBarMessage = WM_APP + 151;
enum Hot : int { kClock = 1, kChip, kCapture, kLanguage, kNotices, kTray, kStatus, kWorldClock, kClipboard, kUpdate };

bool OnBattery() {
    SYSTEM_POWER_STATUS power{};
    return GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
}

// The mean luminance of the area shrunk to a strip (LiquidReadability.Sample).
// Uses a thread-local 32x2 DIBSection + Rust otb_mean_luminance_bgra instead of per-call GDI allocation & 64x GetPixel.
double Luminance(RECT area) {
    constexpr int kWide = 32, kTall = 2;
    if (area.right - area.left < 4 || area.bottom <= area.top) return -1;
    struct Scratch {
        HDC memory = nullptr;
        HBITMAP bitmap = nullptr;
        HGDIOBJ old = nullptr;
        void* bits = nullptr;
        ~Scratch() {
            if (memory && old) SelectObject(memory, old);
            if (bitmap) DeleteObject(bitmap);
            if (memory) DeleteDC(memory);
        }
    };
    // The sampling worker may exit immediately after this call. Own the DIB and DC
    // through Windows FLS so emulated TLS teardown cannot invalidate their owner.
    static ThreadLocal<Scratch> storage;
    auto& scratch = storage.Get();
    HDC screen = GetDC(nullptr);
    if (!screen) return -1;
    if (!scratch.memory) {
        scratch.memory = CreateCompatibleDC(screen);
        if (scratch.memory) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = kWide;
            bmi.bmiHeader.biHeight = -kTall;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            scratch.bitmap = CreateDIBSection(scratch.memory, &bmi, DIB_RGB_COLORS, &scratch.bits, nullptr, 0);
            if (scratch.bitmap) {
                scratch.old = SelectObject(scratch.memory, scratch.bitmap);
                SetStretchBltMode(scratch.memory, HALFTONE);
            }
        }
    }
    double result = -1;
    if (scratch.memory && scratch.bitmap && scratch.bits) {
        if (StretchBlt(scratch.memory, 0, 0, kWide, kTall, screen, area.left, area.top, area.right - area.left, area.bottom - area.top, SRCCOPY)) {
            result = otb_mean_luminance_bgra(static_cast<const uint8_t*>(scratch.bits), kWide * kTall);
        }
    }
    ReleaseDC(nullptr, screen);
    return result;
}

// InputLanguage.Current: the layout of the foreground window; for Korean whether Hangul input is on.
std::wstring InputLanguageName() {
    HWND window = GetForegroundWindow();
    DWORD thread = window ? GetWindowThreadProcessId(window, nullptr) : 0;
    LANGID id = LOWORD(reinterpret_cast<ULONG_PTR>(GetKeyboardLayout(thread)));
    if (id == 0x412) {
        using Ime = HWND(WINAPI*)(HWND);
        static const Ime defaultIme = reinterpret_cast<Ime>(reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"imm32.dll"), "ImmGetDefaultIMEWnd")));
        DWORD_PTR open = 0;
        HWND ime = window && defaultIme ? defaultIme(window) : nullptr;
        // WM_IME_CONTROL / IMC_GETOPENSTATUS, abandoned at once when the window does not answer.
        if (ime) SendMessageTimeoutW(ime, 0x283, 5, 0, SMTO_ABORTIFHUNG, 20, &open);
        return open ? L"한" : L"EN";
    }
    wchar_t name[16]{};
    if (!GetLocaleInfoW(MAKELCID(id, SORT_DEFAULT), LOCALE_SISO639LANGNAME, name, 16)) return L"EN";
    CharUpperW(name);
    return name;
}

void Capsule(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    float radius = (rect.bottom - rect.top) / 2;
    context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get());
}

std::wstring ClockText(const SYSTEMTIME& now) {
    wchar_t text[16];
    swprintf(text, 16, L"%d:%02d", now.wHour % 12 ? now.wHour % 12 : 12, now.wMinute);
    return text;
}

}  // namespace

float TopBar::Height() {
    if(style::companionBar) return 48.f;
    if (!style::dexStyle)
        return 26.f;
    return style::Version() == 95 ? dex::ReferenceBand : dex::Band;
}

float TopBar::PanelTop() {
    float gap = 4;
    if (style::Version() == 95) {
        gap = 8;
    } else if (style::dexStyle) {
        gap = 6;
    }
    return Height() + gap;
}

TopBar::TopBar(bool reserve, std::function<int(bool&)> powerReader) : readPower(std::move(powerReader)) {
    fullscreenMotion.Rest(1);
    left = std::make_unique<Surface>(L"One TaskBar · 상단 상태 왼쪽", false, true);
    right = std::make_unique<Surface>(L"One TaskBar · 상단 상태 오른쪽", false, true);
    left->SetBackdropHidden(true);
    right->SetBackdropHidden(true);
    left->OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(true, m, w, l, r); });
    glance = std::make_unique<Surface>(L"One TaskBar · 보조 상단 활동", false, true);
    glance->OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return GlanceMessage(m, w, l, r); });
    ReloadReferenceOptions();
    right->OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(false, m, w, l, r); });
    audio = std::make_unique<AudioWatcher>(right->Handle());
    wifi = std::make_unique<WifiWatcher>(right->Handle());
    session = std::make_unique<MediaSession>(right->Handle());
    audio->Read(volume, muted);
    network = wifi->Read();
    if(style::companionBar)companionOutput=audio->DeviceName();
    RefreshPower(false);
    language = InputLanguageName();
    chipTone = D2D1::ColorF(48 / 255.f, 52 / 255.f, 60 / 255.f, 235 / 255.f);
    if (reserve) Reserve(true);
    ReadMedia();
    activity::Watch(right->Handle());
    Layout();
    left->Show();
    right->Show();
    SetTimer(right->Handle(), kClockTimer, 1000, nullptr);
    SetTimer(right->Handle(), kLanguageTimer, OnBattery() ? 1500 : 700, nullptr);
    SetTimer(right->Handle(), kWifiTimer, OnBattery() ? 30000 : 10000, nullptr);
    // Once the band has been reserved and the wallpaper shows behind it.
    SetTimer(right->Handle(), kInkTimer, 400, nullptr);
}

TopBar::~TopBar() {
    StopFullscreenHooks();
    FrameClock::Instance().Stop(&fullscreenMotion);
    ResetFinderWing();if(finderWing)finderWing->OnMessage({});
    ClearInlineNotice();
    HideSatellites();
    for(auto& s:satellites)if(s.face)s.face->OnMessage({});
    RetireFixedFaces();fixedLife.reset();
    for(auto& w:fixedWings)if(w)w->OnMessage({});
    FrameClock::Instance().Stop(&homeNoticeSpace);
    ResetHomeNoticeSwipe();
    FrameClock::Instance().Stop(&homeDetailFade);
    FrameClock::Instance().Stop(&glanceAmount);
    FrameClock::Instance().Stop(&referenceHome);
    FrameClock::Instance().Stop(&homeStack);
    glance->OnMessage({});
    activity::Unwatch(right->Handle());
    activityDrop.reset();
    previousActivityDrop.reset();
    pinnedTray.Detach();
    StopCharge();
    ClearArtwork();
    left->OnMessage({});
    right->OnMessage({});
    drop.reset();
    session.reset();
    wifi.reset();
    audio.reset();
    Reserve(false);
}

void TopBar::Reserve(bool on) {
    APPBARDATA data{sizeof(data)};
    data.hWnd = right->Handle();
    if (!on) {
        if (reserved) SHAppBarMessage(ABM_REMOVE, &data);
        custom::maxarea::Released(data.hWnd);
        reserved = false;
        return;
    }
    data.uCallbackMessage = kBarMessage;
    if (!reserved && !SHAppBarMessage(ABM_NEW, &data)) return;
    reserved = true;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(style::companionBar ? style::DockMonitor() : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    if(style::companionBar)right->UseMonitorDpi(MonitorFromRect(&info.rcMonitor,MONITOR_DEFAULTTOPRIMARY));
    data.uEdge = ABE_TOP;
    int band = int(std::max(Height(), style::dockInset) * right->Scale() + .5f);
    data.rc = RECT{info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right, info.rcMonitor.top + band};
    SHAppBarMessage(ABM_QUERYPOS, &data);
    data.rc.bottom = data.rc.top + band;
    if (SHAppBarMessage(ABM_SETPOS,&data)) custom::maxarea::Approved(data.hWnd,MonitorFromRect(&info.rcMonitor,MONITOR_DEFAULTTONULL),data.uEdge,data.rc);
    else custom::maxarea::Released(data.hWnd);
}

D2D1_COLOR_F TopBar::Ink(int side, float alpha) const {
    if(style::companionBar)return D2D1::ColorF(0xF4F5F7,alpha);
    return Light(side) ? D2D1::ColorF(0xF7FAFC, alpha) : D2D1::ColorF(0x10151C, alpha);
}

void TopBar::PlaceTopPill(MONITORINFO& info, float& scale, float& wide) {
    // Left: a button padded 2 around the capsule (8, the time, 8, the date, 8).
    float pill = 8 + draw::TextWidth(clock, ClockSize(), DWRITE_FONT_WEIGHT_SEMI_BOLD) + 8 + draw::TextWidth(date, DateSize(), DWRITE_FONT_WEIGHT_NORMAL) + 8;
    if (style::companionBar) pill = std::clamp(draw::TextWidth(ForegroundName(), 12.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 38, 64.f, std::min(212.f, std::max(64.f, wide * .24f)));
    leftParts = {{kClock, 0, pill + 4}};

    parts.clear();
    float x = 0;
    auto add = [&](int id, float w) {
        parts.push_back(Part{id, x, w});
        x += w;
    };
    if (!style::companionBar && media.active) {
        std::wstring title = media.artist.empty() ? media.title : media.title + L" · " + media.artist;
        add(kChip, 10 + 3 + 13 + 6 + std::min(96.f, draw::TextWidth(title, 11.5f, DWRITE_FONT_WEIGHT_NORMAL) + 1) + 9);
    }
    if (!style::companionBar) AddActivities(x, wide);
    else add(kClock, std::clamp(draw::TextWidth(clock, ClockSize(), DWRITE_FONT_WEIGHT_SEMI_BOLD) + 14.f, 40.f, 90.f));
    add(kCapture, 15 + 18);
    add(kLanguage, draw::TextWidth(language, 11, DWRITE_FONT_WEIGHT_NORMAL) + 16);
    float icons = noticeIcons.empty() ? 7 + 12 + 7 : 7 + noticeIcons.size() * 17.f + (moreNotices ? 7.2f : 0) + 4;
    add(kNotices, icons + 6);
    add(kTray, 11 + 4);
    float battery = batteryLevel >= 0 ? 7 + 46.f : 0;
    float statusSize = 8 + 15 + 5 + 14 + battery + 4 + 6;
    x += pinnedTray.Layout(x, std::max(24.f, std::min(288.f, wide - pill - x - statusSize - 100)), false, Height());
    if (winupdate::RestartPending()) {
        add(kUpdate, 15 + 10);
    }
    add(kStatus, statusSize);
    float rightWidth = x + 4;

    int top = info.rcMonitor.top, band = int(Height() * scale + .5f);
    left->Place(info.rcMonitor.left + int(6 * scale + .5f), top, int((pill + 8) * scale + .5f), band);
    right->Place(info.rcMonitor.left + int((wide - rightWidth - 6) * scale + .5f), top, int(rightWidth * scale + .5f), band);
    left->SetInputArea(D2D1::RectF(0,0,pill+8,Height()));
    right->SetInputArea(D2D1::RectF(0,0,rightWidth,Height()));
    LayoutGlance(info.rcMonitor);
    DrawLeft();
    DrawRight();
}

void TopBar::Layout() {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(style::companionBar ? style::DockMonitor() : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    float scale = right->Scale();
    float wide = (info.rcMonitor.right - info.rcMonitor.left) / scale;

    SYSTEMTIME now{};
    GetLocalTime(&now);
    clock = ClockText(now);
    date = loc::Date(now, L"M월 d일 dddd");

    if(style::companionBar){LayoutReference(info.rcMonitor,now);return;}
    ResetFinderWing();
    if(companionClockClipped){left->SetPresentation(1,true);companionClockClipped=false;}
    if(companionControlsClipped){right->SetPresentation(1,true);companionControlsClipped=false;}

    left->SetSmoothViewport(false);
    right->SetSmoothViewport(false);
    left->SetBackdropHidden(true);
    right->SetBackdropHidden(true);

    if (compactMaterial) {
        compactMaterial = false;
        left->DrawPlate([](ID2D1DeviceContext*) {});
        right->DrawPlate([](ID2D1DeviceContext*) {});
    }

    PlaceTopPill(info, scale, wide);
}

void TopBar::DrawLeft() {
    if(style::companionBar){DrawReferenceStatus();return;}
    if (concealed)
        return;
    left->Draw([&](ID2D1DeviceContext* context) {
        float pill = leftParts.front().width - 4;
        float cy = Height() / 2, half = Height() > 26 ? 12.f : 10.f;
        D2D1_RECT_F capsule = D2D1::RectF(2, cy - half, 2 + pill, cy + half);
        // A nearly clear fill so the whole piece takes the pointer.
        Capsule(context, capsule, hover == kClock ? (Light(0) ? D2D1::ColorF(0xFFFFFF, .2f) : D2D1::ColorF(0x121C26, .14f)) : D2D1::ColorF(0, .012f));
        if (style::companionBar) {
            Capsule(context,capsule,D2D1::ColorF(hover==kClock?0x24262C:0x101216,.96f));
            glyphs::Draw(context, "apps", Ink(0, .8f), D2D1::Point2F(13, cy), 14);
            draw::Label(context, foregroundName, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                        D2D1::RectF(27, cy - half, capsule.right, cy + half), Ink(0), false);
            return;
        }
        float time = draw::TextWidth(clock, ClockSize(), DWRITE_FONT_WEIGHT_SEMI_BOLD);
        draw::Label(context, clock, ClockSize(), DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(10, cy - half, 12 + time, cy + half), Ink(0), false);
        draw::Label(context, date, DateSize(), DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(10 + time + 8, cy - half, capsule.right, cy + half), Ink(0), false);
    });
}

void TopBar::SetPinnedTray(std::shared_ptr<PinnedTraySource> source, std::function<void(const RECT&)> more) {
    pinnedTray.repaint = [this] { if (!concealed) DrawRight(); };
    pinnedTray.more = std::move(more);
    pinnedTray.Attach(right->Handle(), std::move(source));
    Layout();
}

void TopBar::DrawTopNetwork(ID2D1DeviceContext*& context, float& centerY, auto& part, D2D1_RECT_F& capsule) {
    float at = capsule.left + 8;
    if (charging >= 0)
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                           D2D1::IdentityMatrix(), std::clamp(1 - charge.morph, 0.f, 1.f)), nullptr);
    WifiMark mark;
    mark.bars = network.quality >= 75 ? 3 : network.quality >= 40 ? 2 : network.quality > 0 ? 1 : 0;
    mark.generation = network.generation;
    if (network.present)
        glyphs::Draw(context, network.connected ? "wifi" : "wifi-disconnected", Ink(1, network.connected ? 1.f : .55f), D2D1::Point2F(at + 7.5f, centerY), 15, &mark);
    else
        glyphs::Draw(context, "network", Ink(1, .55f), D2D1::Point2F(at + 7.5f, centerY), 15);
    at += 20;
    const char* sound = muted || volume <= 0 ? "mute" : volume <= 33 ? "volume-low" : "volume";
    glyphs::Draw(context, sound, Ink(1), D2D1::Point2F(at + 7, centerY), 14);
    at += 14 + 7;
    if (charging >= 0)
        context->PopLayer();
    if (batteryLevel >= 0) {
        auto motion = charge;
        motion.expandedWidth = std::max(46.f, part.width - 10);
        motion.expandedHeight = 22;
        DrawBatteryPill(context, D2D1::RectF(at, centerY - 9, at + 46, centerY + 9), batteryLevel, batteryConnected, charging >= 0 ? &motion : nullptr);
    }
}

void TopBar::DrawNoticeCapsule(ID2D1DeviceContext*& context, float& centerY, D2D1_RECT_F& capsule) {
    if (noticeIcons.empty()) {
        glyphs::Draw(context, "notification", Ink(1), D2D1::Point2F((capsule.left + capsule.right) / 2, centerY), 12);
        return;
    }
    float at = capsule.left + 7;
    for (const auto& icon : noticeArt) {
        if (icon.bitmap)
            context->DrawBitmap(icon.bitmap.Get(), D2D1::RectF(at, centerY - 6.5f, at + 13, centerY + 6.5f), 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        at += 17;
    }
    if (moreNotices) {
        Com<ID2D1SolidColorBrush> dot;
        context->CreateSolidColorBrush(Ink(1), dot.Put());
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(at + 2.6f, centerY), 1.6f, 1.6f), dot.Get());
    }
    return;
}

void TopBar::DrawActivityTitle(ID2D1DeviceContext*& context, float& centerY, auto& part, float& x) {
    D2D1_RECT_F chip = D2D1::RectF(x + 10, centerY - 9, x + part.width, centerY + 9);
    Capsule(context, chip, chipTone);
    D2D1_RECT_F art = D2D1::RectF(chip.left + 3, centerY - 6.5f, chip.left + 16, centerY + 6.5f);
    if (coverArt.bitmap)
        draw::Cover(context, coverArt.bitmap.Get(), art, 4);
    std::wstring title = media.artist.empty() ? media.title : media.title + L" · " + media.artist;
    draw::Label(context, title, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(art.right + 6, centerY - 9, chip.right - 9, centerY + 9),
                D2D1::ColorF(0xFFFFFF), false);
    return;
}

void TopBar::DrawTopChevron(ID2D1DeviceContext*& context, float& centerY, float& half, auto& part, float& x) {
    D2D1_POINT_2F centre = D2D1::Point2F(x + part.width / 2, centerY);
    Capsule(context, D2D1::RectF(x, centerY - half, x + part.width, centerY + half), D2D1::ColorF(0, .012f));
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    context->SetTransform(D2D1::Matrix3x2F::Rotation(90, centre) * outer);
    glyphs::Draw(context, "chevron", Ink(1), centre, 11);
    context->SetTransform(outer);
    return;
}

void TopBar::DrawDexCapture(ID2D1DeviceContext*& context, float& centerY, float& half, D2D1_COLOR_F& tint, D2D1_COLOR_F& lit) {
    for (const Part& part : parts) {
        if (DrawActivityPart(context, part, centerY)) continue;
        float x = part.left;
        bool over = hover == part.id;
        switch (part.id) {
        case kClock:
            draw::Label(context, clock, ClockSize(), DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(x, 0, x + part.width, Height()), Ink(1), false);
            break;
        case kChip: {
            DrawActivityTitle(context, centerY, part, x);
            break;
        }
        case kCapture:
            Capsule(context, D2D1::RectF(x + 4, centerY - half, x + part.width - 4, centerY + half), over ? tint : D2D1::ColorF(0, .012f));
            glyphs::Draw(context, "dex-capture", Ink(1), D2D1::Point2F(x + part.width / 2, centerY), 15);
            break;
        case kLanguage:
            Capsule(context, D2D1::RectF(x + 2, centerY - half, x + part.width - 2, centerY + half), over ? tint : D2D1::ColorF(0, .012f));
            draw::Label(context, language, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(x, centerY - half, x + part.width, centerY + half), Ink(1), false);
            break;
        case kNotices: {
            D2D1_RECT_F capsule = D2D1::RectF(x + 3, centerY - half, x + part.width - 3, centerY + half);
            Capsule(context, capsule, over ? lit : tint);
            DrawNoticeCapsule(context, centerY, capsule);
            break;
        }
        case kTray: {
            DrawTopChevron(context, centerY, half, part, x);
            break;
        }
        case kUpdate: {
            Capsule(context, D2D1::RectF(x + 2, centerY - half, x + part.width - 2, centerY + half), over ? lit : D2D1::ColorF(0, .012f));
            glyphs::Draw(context, "windows-update", Ink(1), D2D1::Point2F(x + part.width / 2, centerY), 15);
            break;
        }
        case kStatus: {
            D2D1_RECT_F capsule = D2D1::RectF(x + 3, centerY - half, x + part.width - 3, centerY + half);
            Capsule(context, capsule, over ? lit : tint);
            DrawTopNetwork(context, centerY, part, capsule);
            break;
        }
        }
    }
}

void TopBar::DrawRight() {
    if(style::companionBar){DrawReferenceRight();return;}
    if (concealed)
        return;
    right->Draw([&](ID2D1DeviceContext* context) {
        PrepareArtwork(context);
        float cy = Height() / 2, half = Height() > 26 ? 12.f : 10.f;
        D2D1_COLOR_F tint = Light(1) ? D2D1::ColorF(0xFFFFFF, .2f) : D2D1::ColorF(0x121C26, .14f);
        D2D1_COLOR_F lit = Light(1) ? D2D1::ColorF(0xFFFFFF, .32f) : D2D1::ColorF(0x121C26, .22f);
        if(style::companionBar && !parts.empty()){
            const auto& last=parts.back();Capsule(context,D2D1::RectF(2,cy-half,last.left+last.width+2,cy+half),D2D1::ColorF(0x101216,.96f));
            tint=D2D1::ColorF(0xFFFFFF,.055f);lit=D2D1::ColorF(0xFFFFFF,.13f);
        }
        pinnedTray.Draw(context, Ink(1));
        DrawDexCapture(context, cy, half, tint, lit);
    });
}

void TopBar::ReadMedia() {
    if (!probe) {
        media = session->Read();
        if (!style::companionBar && !Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["ShowNowBar"].Bool(true)) media.active = false;
    }
    if (drop) drop->Update(media);
    if(!probe)ReadActivities();
}

void TopBar::SetNotices(const std::vector<NotificationFeed::Item>& items) {
    if(!inlineNotice.live.empty()){
        inlineNotice.Retain(items);
        if(inlineNotice.live.empty())UpdateInlineFace();
        else {
            const auto& id=inlineNotice.live.front();
            const auto current=std::find_if(items.begin(),items.end(),[&](const auto& item){return item.id==id.id&&item.appId==id.appId;});
            if(current!=items.end())UpdateInlineFace(&*current); // Includes late app logos and replacement text.
        }
    }
    std::vector<Com<IWICBitmapSource>> icons;
    std::vector<std::wstring> apps;
    bool more = false;
    for (const auto& item : items) {  // newest first
        if (!item.logo) continue;
        const std::wstring& app = item.appId.empty() ? item.app : item.appId;
        if (std::find(apps.begin(), apps.end(), app) != apps.end()) continue;
        if (apps.size() == 3) {
            more = true;
            break;
        }
        apps.push_back(app);
        icons.push_back(item.logo);
    }
    UpdateHomeNotices(items);
    bool same = apps == noticeApps && more == moreNotices && icons.size() == noticeIcons.size();
    for (size_t i = 0; same && i < icons.size(); ++i)
        same = icons[i].Get() == noticeIcons[i].Get();
    if (same)
        return;
    noticeApps = apps;
    noticeIcons = icons;
    moreNotices = more;
    if (!concealed) Layout();
}

D2D1_COLOR_F TopBar::CompactDockInk(int piece, float alpha) const {
    const bool dark = dock_look::AdaptiveInkEnabled() && compactInkKnown[piece]
        ? compactDarkInk[piece] : dock_look::DefaultDarkInk();
    return dock_look::Ink(dark ? 1.f : 0.f, alpha);
}

void TopBar::SampleInk() {
    if (style::companionBar) {
        if (compactInkBusy || probe || !dock_look::AdaptiveInkEnabled()) return;
        std::array<RECT, 3> areas{};
        left->VisibleFootprint(areas[0]);
        if (referenceShowQuick) right->VisibleFootprint(areas[1]);
        if (!HomeInMotion()) glance->VisibleFootprint(areas[2]);
        compactInkBusy = true;
        const HWND target = right->Handle();
        std::thread([areas, target] {
            for (size_t piece = 0; piece < areas.size(); ++piece) {
                const double value = dock_look::SampleLuminance(areas[piece]);
                PostMessageW(target, kInkMessage, WPARAM(piece + 2), value < 0 ? -1 : LPARAM(value * 10000));
            }
        }).detach();
        return;
    }
    // The 2 px edge of each piece's band: the wallpaper, never an app window under the bar, never the bar's own text.
    HWND target = right->Handle();
    const Surface* pieces[2] = {left.get(), right.get()};
    for (int side = 0; side < 2; ++side) {
        RECT box{};
        GetWindowRect(pieces[side]->Handle(), &box);
        box.bottom = box.top + std::max(2, int(2 * pieces[side]->Scale() + .5f));
        std::thread([box, target, side] {
            double value = Luminance(box);
            PostMessageW(target, kInkMessage, WPARAM(side), value < 0 ? -1 : LPARAM(value * 10000));
        }).detach();
    }
}

void TopBar::UseInk(int side, double behind) {
    // Two thresholds, so a value near the middle cannot make the text flip back and forth.
    bool light = inkKnown[side] ? (lightText[side] ? behind < .60 : behind < .50) : behind < .55;
    inkKnown[side] = true;
    if (light == lightText[side]) return;
    lightText[side] = light;
    if (side) DrawRight();
    else DrawLeft();
}

void TopBar::Refresh() {
    if(!style::companionBar)RetireFixedFaces();
    if (!style::companionBar && calendarSourceHidden && retireCalendarFace) retireCalendarFace();
    if (style::companionBar) {
        ReloadReferenceOptions();
        for (auto& known : compactInkKnown) known = false;
    }
    if (!style::Animations() || !Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["ChargeAnimation"].Bool(true))
        StopCharge();
    RefreshPower(false);
    if (reserved) Reserve(true);
    if (!concealed) {
        Layout();
        if(finderWing && finderWing->Visible())DrawFinderWing();
    }
    SetTimer(right->Handle(), kInkTimer, 400, nullptr);
    RefreshFullscreenScene();
}

bool TopBar::CardOpen() const { return HomeInMotion() || (drop && drop->Visible()) || (activityDrop && activityDrop->Visible()); }

void TopBar::OnBlack(bool black) {
    if (onBlack == black) return;
    onBlack = black;
    if (!concealed) Layout();
}

void TopBar::Raise() {
    for (Surface* piece : {left.get(), right.get(), glance.get(), finderWing.get()})
        if(piece && piece->Visible()) SetWindowPos(piece->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void TopBar::Conceal(bool away) {
    if (concealed == away) return;
    concealed = away;
    if (away) {
        ResetFinderWing();
        RetireFixedFaces();
        if(placeCompanionDockStatus)placeCompanionDockStatus({});
        if(calendarSourceHidden && retireCalendarFace)retireCalendarFace();
        StopCharge();
        ClearArtwork();
        if (drop) drop->HideNow();
        HideActivities();
        left->Hide();
        right->Hide();
        glance->Hide();
        ResetReferenceInteraction();
    } else {
        RefreshPower(false);
        Layout();
        left->Show();
        right->Show();
    }
}

bool TopBar::Contains(POINT screen) const {
    if (style::companionBar && !fullscreenInteractive) return false;
    if(finderWing && finderWing->Visible() && finderWing->ElasticContains(screen))return true;
    if(style::companionBar&&companionDockStatusHit&&companionDockStatusHit(screen))return true;
    RECT box{};
    for(const auto& w:fixedWings)if(w&&w->Visible()&&w->ElasticContains(screen))return true;
    for (const Surface* piece : {left.get(), right.get(), glance.get()})
        if(!(piece==right.get()&&fixedSourceSuppressed) && piece->Visible() && (style::companionBar
            ?piece->ElasticContains(screen):(GetWindowRect(piece->Handle(),&box)&&PtInRect(&box,screen))))return true;
    return false;
}

HWND TopBar::LeftWindow() const { return left->Handle(); }

void TopBar::ProbeMedia() {
    probe = true;
    media = MediaCard::Sample();
    ReadMedia();
    Layout();
    Press(kChip);
}

void TopBar::CloseMedia() {
    if (drop) drop->HideNow();
    HideActivities();
    probe = false;
    ReadMedia();
    Layout();
}

void TopBar::PressDropTarget() {
    if (!drop) {
        drop = std::make_unique<MediaDrop>();
        drop->openSound = openSound;
        drop->openFullscreen = openFullscreen;
        drop->openOutput = openOutput;
        drop->source = session.get();
        drop->SetOwnedArea([this](POINT at) { return Contains(at); });
    }
    RECT box{};
    GetWindowRect(right->Handle(), &box);
    for (const Part& part : parts) {
        if (part.id == kChip) {
            drop->anchorRight = float(box.left) + (part.left + part.width) * right->Scale();
            drop->anchorCenter = float(box.left) + (part.left + part.width / 2) * right->Scale();
        }
    }
    if (style::companionBar && glance->Visible()) {
        glance->VisibleFootprint(box);
        drop->anchorPixels=float(box.right-box.left);
        drop->anchorCenter = (box.left + box.right) * .5f;
        drop->anchorRight = float(box.right);
    }
    drop->companion = style::companionBar;
    drop->openWithoutFocus=style::companionBar && glanceHoverOpening;
    drop->FromTop(3);
    drop->SetOutput(audio->DeviceName());
    drop->Play(media);
}

void TopBar::PrepareCompanionPanel(int& id) {
    if(id==kClock)beforeCompanionOpen(CompanionPanel::Calendar);
    else if(id==kNotices)beforeCompanionOpen(CompanionPanel::Notifications);
    else if(id==kStatus)beforeCompanionOpen(CompanionPanel::Quick);
    else if(id==kClipboard)beforeCompanionOpen(CompanionPanel::Clipboard);
    else if(id==kChip)beforeCompanionOpen(CompanionPanel::Media);
}

void TopBar::OpenCalendarCapsule() {
    RECT capsule{};
    if (style::companionBar && openCalendarFromCapsule && left && left->VisibleFootprint(capsule) && !IsRectEmpty(&capsule))
        openCalendarFromCapsule(capsule);
    else if (openCalendar)
        openCalendar();
    return;
}

void TopBar::HandleTopAction(int& id) {
    switch (id) {
    case kClock: {
        OpenCalendarCapsule();
        break;
    }
    case kChip: {
        if (drop && drop->Visible()) {
            drop->Close();
            break;
        }
        PressDropTarget();
        break;
    }
    case kCapture:
        shell::Open(L"ms-screenclip:");
        break;
    case kLanguage:
        shell::WindowsKey(VK_SPACE);
        break;
    case kNotices:
        if (openNotices) openNotices();
        break;
    case kTray:
        if (openTray) openTray();
        break;
    case kUpdate: {
        POINT at{};
        input::PointerPosition(&at);
        int choice = glass_menu::Run({{1, loc::T(L"업데이트 후 다시 시작"), "windows-update"},
                                      {2, loc::T(L"업데이트 후 종료"), "power"},
                                      {},
                                      {3, loc::T(L"Windows 업데이트 열기"), "settings"}},
                                     at);
        if (choice == 1) {
            winupdate::RestartWithUpdate();
        } else if (choice == 2) {
            winupdate::ShutdownWithUpdate();
        } else if (choice == 3) {
            winupdate::OpenSettings();
        }
        break;
    }
    case kWorldClock:
        activity::OpenClock();
        break;
    case kClipboard:
        if(style::companionBar&&openCompanionClipboard)openCompanionClipboard(CompanionButtonBounds(kClipboard));
        break;
    case kStatus:
        if (openQuick) openQuick();
        break;
    }
}

void TopBar::Press(int id) {
    if (style::companionBar && !fullscreenInteractive) return;
    // Peer dismissal can synchronously repack the row in reduced motion. Keep the slot that actually received the click.
    struct EndPress{int& id;~EndPress(){id=0;}} endPress{pressedFixedId};
    if(style::companionBar&&(id==5||id==7||id==kCompanionClipboard)){pressedFixedBounds=CompanionButtonBounds(id);pressedFixedId=id;}
    if (style::companionBar && beforeCompanionOpen) {
        PrepareCompanionPanel(id);
    }
    if (PressActivity(id)) return;
    HideActivities();
    if (id != kChip && drop) drop->HideNow();
    HandleTopAction(id);
}

void TopBar::UpdateCompanionTime() {
    if (fullscreenWatch && style::companionBar) ObserveFullscreen(GetForegroundWindow());
    RefreshPower(true);  // cheap fallback if a device/driver missed the power broadcast
    SYSTEMTIME now{};
    GetLocalTime(&now);
    if (!probe&&!activities.empty()) ReadActivities();
    const DWORD previous = foregroundPid;
    if (!concealed && style::companionBar) ForegroundName();
    if (!concealed && (!activities.empty() || clock != ClockText(now) || previous != foregroundPid ||
        (style::companionBar && HomeInMotion()))) {
        Layout();
    } else if(!concealed && style::companionBar) {
        const auto shown=companion_clock::Time(now);
        if(referenceTime!=shown) {
            referenceTime=shown;
            DrawReferenceStatus();
        }
    }
}

bool TopBar::ResolveTopPiece(WPARAM& wParam, LPARAM& lParam) {
    const int piece = int(wParam - 2);
    if (piece == 2) compactInkBusy = false;
    if (lParam < 0 || concealed || !style::companionBar || !dock_look::AdaptiveInkEnabled()) return true;
    const bool known = compactInkKnown[piece];
    const bool prev = known ? compactDarkInk[piece] : dock_look::DefaultDarkInk();
    const bool dark = dock_look::SampleDarkInk(lParam / 10000.0, known, prev);
    compactInkKnown[piece] = true;
    compactDarkInk[piece] = dark;
    if (dark == prev) return true;
    if (piece == 0) DrawReferenceStatus();
    else if (piece == 1) DrawReferenceRight();
    else DrawGlance();
    return false;
}

void TopBar::UpdateInputLanguage() {
    std::wstring next = InputLanguageName();
    if (!concealed && next != language) {
        language = next;
        Layout();
    }
}

bool TopBar::RefreshPinnedTray() {
    size_t before = pinnedTray.Count();
    if (pinnedTray.Update() && !concealed) {
        if (before != pinnedTray.Count())
            Layout();
        else
            DrawRight();
    }
    return true;
}

bool TopBar::TrackTopPiece(auto& piece, auto& at, auto& repaint, bool& tracking) {
    if (!tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, piece.Handle(), 0};
        tracking = TrackMouseEvent(&track) != FALSE;
    }
    int id = at();
    if(id!=companionHoverId || companionHoverHost!=piece.Handle())ArmCompanionHover(piece.Handle(),id);
    if (id != hover) {
        hover = id;
        repaint();
    }
    return true;
}

bool TopBar::UpdateChargeVisibility(LRESULT& result) {
    StopCharge();
    if (!concealed)
        DrawRight();
    result = TRUE;
    return true;
}

std::optional<bool> TopBar::HandleTopPointer(UINT& message, LRESULT& result, auto& piece, auto& at, auto& repaint,
    bool& tracking) {
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    case WM_MOUSEMOVE: {
        return TrackTopPiece(piece, at, repaint, tracking);
    }
    case WM_MOUSELEAVE:
        CancelCompanionHover(piece.Handle());
        tracking = false;
        hover = 0;
        repaint();
        return true;
    case WM_LBUTTONDOWN:
        CancelCompanionHover(piece.Handle());
        down = at();
        return true;
    case WM_LBUTTONUP: {
        int id = at();
        if (id && id == down) Press(id);
        down = 0;
        return true;
    }
    }
    return std::nullopt;
}

std::optional<bool> TopBar::HandleTopTimer(UINT& message, WPARAM& wParam, auto& piece) {
    switch (message) {
    case WM_TIMER:
        if(wParam==kCompanionHoverTimer)return InvokeCompanionHover(piece.Handle());
        if (wParam == kClockTimer) {
            UpdateCompanionTime();
        } else if (wParam == kLanguageTimer) {
            UpdateInputLanguage();
        } else if (wParam == kWifiTimer) {
            network = wifi->Read();
            if (!concealed) DrawRight();
        } else if (wParam == kInkTimer) {
            // A slow fallback after the first reading.
            SetTimer(right->Handle(), kInkTimer, style::companionBar ? (OnBattery() ? 2000 : 1000)
                                                                     : (OnBattery() ? 300000 : 120000), nullptr);
            if (!concealed) SampleInk();
        } else {
            return false;
        }
        return true;
    }
    return std::nullopt;
}

std::optional<bool> TopBar::HandleTopSystemEvent(UINT& message, bool& isLeft, WPARAM& wParam, LPARAM& lParam, LRESULT& result) {
    switch (message) {
    case WM_POWERBROADCAST:
        if (isLeft)
            return false;
        if (wParam == PBT_APMPOWERSTATUSCHANGE || wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
            RefreshPower(true);
            if(style::companionBar && !concealed) Layout();
            result = TRUE;
            return true;
        }
        if (wParam == PBT_APMSUSPEND) {
            return UpdateChargeVisibility(result);
        }
        return false;
    case kInkMessage:
        if (wParam >= 2 && wParam <= 4) {
            if (ResolveTopPiece(wParam, lParam)) return true;
        } else if (lParam >= 0 && !style::companionBar) UseInk(wParam ? 1 : 0, lParam / 10000.0);
        return true;
    case kFullscreenObserve:
        fullscreenQueued = false;
        ObserveFullscreen(GetForegroundWindow());
        return true;
    case kBarMessage:
        if (wParam == ABN_FULLSCREENAPP) {
            if (style::companionBar) ObserveFullscreen(GetForegroundWindow());
            else Conceal(lParam != 0);
        }
        else if (wParam == ABN_POSCHANGED) Reserve(true);
        return true;
    }
    return std::nullopt;
}

std::optional<bool> TopBar::HandleTopDeviceEvent(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case AudioWatcher::kVolumeMessage:
        volume = int(wParam);
        muted = lParam != 0;
        DrawRight();
        if(style::companionBar && !concealed && HomeInMotion()) DrawReferenceHome();
        return true;
    case AudioWatcher::kDeviceMessage:
        if(probe)return true;
        audio->Rebind();
        audio->Read(volume, muted);
        if(style::companionBar){auto endpoint=audio->DeviceName();companion::OutputChanged(companionOutput,endpoint,GetTickCount64());companionOutput=endpoint;if(!concealed)Layout();}
        if (drop) {
            drop->SetOutput(audio->DeviceName());
        }
        DrawRight();
        return true;
    case WifiWatcher::kWifiMessage:
        if(probe)return true;
        network = wifi->Read();
        DrawRight();
        return true;
    case MediaSession::kMediaMessage:
        ReadMedia();
        if (!concealed) Layout();
        return true;
    }
    return std::nullopt;
}

bool TopBar::Message(bool isLeft, UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (!isLeft && message == PinnedTraySource::kChanged) {
        return RefreshPinnedTray();
    }
    if (!isLeft && !style::companionBar && pinnedTray.Message(message, l, right->Scale()))
        return true;
    Surface& piece = isLeft ? *left : *right;
    const std::vector<Part>& row = isLeft ? leftParts : parts;
    auto at = [&] {
        float x = GET_X_LPARAM(l) / piece.Scale();
        for (const Part& part : row)
            if (x >= part.left && x < part.left + part.width) return part.id;
        return 0;
    };
    auto repaint = [&] {
        if (isLeft) DrawLeft();
        else DrawRight();
    };
    bool& tracking = isLeft ? trackingLeft : trackingRight;
    if (auto handled = HandleTopPointer(message, result, piece, at, repaint, tracking)) return *handled;
    if (auto handled = HandleTopTimer(message, w, piece)) return *handled;
    if (auto handled = HandleTopSystemEvent(message, isLeft, w, l, result)) return *handled;
    if (auto handled = HandleTopDeviceEvent(message, w, l)) return *handled;
    switch (message) {
    case activity::kChangedMessage:
        if(probe)return true;
        ReadActivities();
        if (!concealed) Layout();
        return true;
    }
    return false;
}

RECT TopBar::TrayChevron() const {
    RECT box{};
    GetWindowRect(right->Handle(), &box);
    float scale = right->Scale();
    for (const Part& part : parts)
        if (part.id == kTray) {
            box.left += LONG(part.left * scale);
            box.right = box.left + LONG(part.width * scale);
        }
    return box;
}

}  // namespace otb
