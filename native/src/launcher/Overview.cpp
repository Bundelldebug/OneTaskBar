#include "launcher/Overview.h"
#include "gfx/Colours.h"
#include "shell/AdminSupport.h"

#include <objbase.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

#include "gfx/FrameClock.h"
#include "core/Background.h"
#include "core/Com.h"
#include "core/Json.h"
#include "settings/PrefSpecs.h"
#include "core/Log.h"
#include "shell/Icons.h"
#include "shell/Pins.h"
#include "shell/StartKey.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {

// The public IVirtualDesktopManager, declared here (MinGW leaves it out). In a named namespace: GCC devirtualises calls
// through interfaces it can see no other implementation of (anonymous namespace), which crashes on COM objects.
namespace com {
struct VirtualDesktopManager : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE IsWindowOnCurrentVirtualDesktop(HWND window, BOOL* current) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetWindowDesktopId(HWND window, GUID* desktop) = 0;
    virtual HRESULT STDMETHODCALLTYPE MoveWindowToDesktop(HWND window, REFGUID desktop) = 0;
};
}  // namespace com

namespace {

constexpr UINT_PTR kRefresh = 1;
const wchar_t kRoot[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops";

const CLSID kManagerClass = {0xaa509086, 0x5ca9, 0x4c25, {0x8f, 0x95, 0x58, 0x9d, 0x3c, 0x07, 0xb4, 0x8a}};
const IID kManagerId = {0xa5cd92ff, 0x29be, 0x454c, {0x8d, 0x04, 0xd8, 0x28, 0x79, 0xfb, 0x3f, 0x1b}};

bool Empty(const GUID& id) {
    static const GUID none{};
    return IsEqualGUID(id, none);
}

std::vector<unsigned char> Binary(const wchar_t* key, const wchar_t* name) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_BINARY, nullptr, nullptr, &size) != ERROR_SUCCESS || !size || size > 16 * 256) return {};
    std::vector<unsigned char> data(size);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_BINARY, nullptr, data.data(), &size) != ERROR_SUCCESS) return {};
    data.resize(size);
    return data;
}

// VirtualDesktops.Decode: the registry's list of 16-byte ids.
std::vector<GUID> Decode(const std::vector<unsigned char>& data) {
    std::vector<GUID> ids;
    if (data.empty() || data.size() % 16) return ids;
    for (size_t at = 0; at < data.size(); at += 16) {
        GUID id;
        std::memcpy(&id, data.data() + at, 16);
        if (!Empty(id)) ids.push_back(id);
    }
    return ids;
}

GUID CurrentDesktop() {
    auto ids = Decode(Binary(kRoot, L"CurrentVirtualDesktop"));
    return ids.size() == 1 ? ids[0] : GUID{};
}

std::wstring DesktopName(const GUID& id, size_t number) {
    wchar_t text[64] = L"";
    StringFromGUID2(id, text, 64);
    std::wstring key = std::wstring(kRoot) + L"\\Desktops\\" + text;
    wchar_t name[128] = L"";
    DWORD size = sizeof(name);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"Name", RRF_RT_REG_SZ, nullptr, name, &size) == ERROR_SUCCESS && name[0]) return name;
    return L"데스크톱 " + std::to_wstring(number);
}

// DesktopPreviewStore / DesktopOverview.AspectOf: the thumbnail shows the client area, so a card follows its shape.
float AspectOf(HWND window) {
    RECT client{};
    if (!IsIconic(window) && GetClientRect(window, &client) && client.right > 40 && client.bottom > 40)
        return std::clamp(float(client.right) / client.bottom, .45f, 2.6f);
    return 1.6f;
}

struct Box {
    float x, y, w, h;
};

static std::vector<Box> FitWindowBoxes(float& height, auto& boxes) {
    float bottom = 0;
    for (const auto& box : boxes) bottom = std::max(bottom, box.y + box.h);
    float shift = std::max(0.f, (height - bottom) / 2);
    for (auto& box : boxes) box.y += shift;
    return boxes;
}

static bool ArrangeRows(auto& aspects, float& width, float& height, const float& kSide, const float& kGap,
    const float& kStretch, const float& kVertical, auto& boxes, float& row) {
    std::vector<std::vector<size_t>> rows(1);
    float used = 0;
    for (size_t i = 0; i < aspects.size(); ++i) {
        float w = row * aspects[i] + kSide;
        if (!rows.back().empty() && used + kGap + w > width) {
            rows.emplace_back();
            used = 0;
        }
        used += (rows.back().empty() ? 0 : kGap) + w;
        rows.back().push_back(i);
    }
    float y = 0;
    for (size_t r = 0; r < rows.size(); ++r) {
        const auto& items = rows[r];
        float sum = kGap * (items.size() - 1), preview = 0;
        for (size_t i : items) {
            sum += row * aspects[i] + kSide;
            preview += row * aspects[i];
        }
        float scale = 1;
        if (rows.size() > 1 && (r + 1 < rows.size() || sum >= width * .6f))
            scale = std::max(1.f, std::min(kStretch, (width - kGap * (items.size() - 1) - kSide * items.size()) / preview));
        float x = std::max(0.f, (width - (preview * scale + kSide * items.size() + kGap * (items.size() - 1))) / 2);
        float tall = row * scale + kVertical;
        for (size_t i : items) {
            float w = row * aspects[i] * scale + kSide;
            boxes[i] = Box{x, y, w, tall};
            x += w + kGap;
        }
        y += tall + kGap;
    }
    if (y - kGap <= height) return true;
    return false;
}

// The sheet (DIPs): its margins around a header with the desktops, the workspace and a footer. The workspace has room
// above and below and a padding; the cards fill it under a caption.
constexpr float kSideMargin = 28, kTopMargin = 18, kBottomMargin = 24, kHeader = 132, kFooter = 48;
constexpr float kWorkAbove = 8, kWorkBelow = 12, kPadding = 16, kCaption = 30;
constexpr float kSpare = 12;  // left free under the cards
constexpr float kCardsTop = kTopMargin + kHeader + kWorkAbove + kPadding;

// DesktopPacking: rows of cards that keep their windows' shapes, at the biggest row height that fits; a nearly full
// row is stretched so its edges line up.
std::vector<Box> Pack(const std::vector<float>& aspects, float width, float height) {
    constexpr float kSide = 18, kVertical = 48, kGap = 18, kStretch = 1.35f;
    std::vector<Box> boxes(aspects.size());
    if (aspects.empty()) return boxes;
    float widest = *std::max_element(aspects.begin(), aspects.end());
    float ceiling = std::min(560.f, std::max(40.f, (width - kSide) / std::max(.3f, widest)));
    for (float row = ceiling; row >= 40; row -= 4) {
        if (ArrangeRows(aspects, width, height, kSide, kGap, kStretch, kVertical, boxes, row)) break;
    }
    return FitWindowBoxes(height, boxes);
}

std::wstring Source(const AppWindow& window) { return !window.appId.empty() ? L"shell:AppsFolder\\" + window.appId : window.executable; }
std::wstring Identity(const AppWindow& window) { return !window.appId.empty() ? window.appId : window.executable; }

D2D1_RECT_F Offset(const D2D1_RECT_F& box, float y) { return D2D1::RectF(box.left, box.top + y, box.right, box.bottom + y); }

}  // namespace

Overview::Overview() : surface(L"One TaskBar · 데스크톱 전환", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
}

Overview::~Overview() {
    prepare = nullptr;
    HideNow();
}

void Overview::Toggle() {
    if (Visible()) Dismiss();
    else Open();
}

void Overview::ProbeShow() {
    probing = true;
    Open();
}

float Overview::ContentHeight(const MONITORINFO& info, float scale, float dockBelow) {
    // Work area and dock both start at the screen edge. Count their overlap
    // once, including while the dock is floating or temporarily auto-hidden.
    const float full = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
    const float workBottom = (info.rcWork.bottom - info.rcMonitor.top) / scale;
    return std::min(workBottom, full - dockBelow);
}

void Overview::SafeInsets(const MONITORINFO& info, float scale, bool hasDock, float& left, float& top, float& right, float& bottom) {
    const float workLeft = std::max(0.f, (info.rcWork.left - info.rcMonitor.left) / scale);
    const float workTop = std::max(0.f, (info.rcWork.top - info.rcMonitor.top) / scale);
    const float workRight = std::max(0.f, (info.rcMonitor.right - info.rcWork.right) / scale);
    const float workBottom = std::max(0.f, (info.rcMonitor.bottom - info.rcWork.bottom) / scale);
    const float sideBand = std::max(style::DockReserved(), (style::kDockThickness + 2 * style::kSideDockMargin) * style::DockZoom());
    const float dockLeft = hasDock && style::dockEdge == 0 ? sideBand : 0.f;
    const float dockRight = hasDock && style::dockEdge == 2 ? sideBand : 0.f;
    const float dockTop = hasDock ? (style::DockAtTop() ? style::DockReserved() : style::dockInset) : 0.f;
    const float dockBottom = hasDock ? style::DockBelow() : 0.f;
    left = std::max(workLeft, dockLeft);
    top = std::max(workTop, dockTop);
    right = std::max(workRight, dockRight);
    bottom = std::max(workBottom, dockBottom);
}

void Overview::DrawBackdropPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, int mode) {
    if (mode == 1) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kOverviewShade, style::Day() ? .22f : .34f), brush.Put());
        if (brush) context->FillRectangle(shape, brush.Get());
        return;
    }
    if (mode == 2) {
        Com<ID2D1Bitmap1> source;
        if (wallpaper.picture) context->CreateBitmapFromWicBitmap(wallpaper.picture.Get(), nullptr, source.Put());
        Com<ID2D1Bitmap> frosted;
        if (source && !style::Light()) {
            Com<ID2D1BitmapRenderTarget> target;
            if (SUCCEEDED(context->CreateCompatibleRenderTarget(source->GetSize(), target.Put()))) {
                if (auto draw = target.As<ID2D1DeviceContext>()) {
                    constexpr CLSID gaussian = {0x1FEB6D69, 0x2FE6, 0x4AC9, {0x8C, 0x58, 0x1D, 0x7F, 0x93, 0xE7, 0xA6, 0xA5}};
                    Com<ID2D1Effect> effect;
                    if (SUCCEEDED(draw->CreateEffect(gaussian, effect.Put()))) {
                        float deviation = 14.f;
                        UINT32 hard = 1;
                        effect->SetValue(0, D2D1_PROPERTY_TYPE_FLOAT, reinterpret_cast<const BYTE*>(&deviation), sizeof(deviation));
                        effect->SetValue(2, D2D1_PROPERTY_TYPE_ENUM, reinterpret_cast<const BYTE*>(&hard), sizeof(hard));
                        effect->SetInput(0, source.Get());
                        target->SetDpi(96, 96);
                        target->BeginDraw();
                        target->Clear(D2D1::ColorF(colour::kBlack, 0));
                        draw->DrawImage(effect.Get());
                        if (SUCCEEDED(target->EndDraw())) target->GetBitmap(frosted.Put());
                    }
                }
            }
        }
        ID2D1Bitmap* image = frosted ? frosted.Get() : static_cast<ID2D1Bitmap*>(source.Get());
        if (image) {
            context->DrawBitmap(image, shape, 1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        } else {
            Com<ID2D1SolidColorBrush> fill;
            context->CreateSolidColorBrush(D2D1::ColorF(GetRValue(wallpaper.average) / 255.f,
                                                        GetGValue(wallpaper.average) / 255.f,
                                                        GetBValue(wallpaper.average) / 255.f, 1.f),
                                           fill.Put());
            if (fill) context->FillRectangle(shape, fill.Get());
        }
        Com<ID2D1SolidColorBrush> scrim;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack, style::Day() ? .18f : .36f), scrim.Put());
        if (scrim) context->FillRectangle(shape, scrim.Get());
        return;
    }
    material::GlassPlate(context, shape, 0, false, 1);
}

void Overview::Open() {
    style::Reload();
    if (prepare) prepare();
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO info{sizeof(info)};
    const auto display = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    GetMonitorInfoW(display, &info);
    surface.UseMonitorDpi(display);
    monitor = info.rcMonitor;
    // The current desktop's picture is taken before the sheet covers it.
    if (!surface.Visible()) Capture(CurrentDesktop(), monitor);
    Read();
    catalog = LoadCatalog();
    from = surface.Visible() ? progress : 0;
    leaving = false;
    hover = down = kNone;
    scrollStrip = 0;
    const Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    const std::wstring dockMon = settings["DockMonitor"].String();
    const bool hasDock = dockMon.empty() || display == style::DockMonitor();
    const int bgMode = prefs::kOverviewBackground.Read(settings);
    surface.Place(monitor.left, monitor.top, monitor.right - monitor.left, monitor.bottom - monitor.top);
    width = (monitor.right - monitor.left) / surface.Scale();
    const float fullHeight = (monitor.bottom - monitor.top) / surface.Scale();
    float insetBottom = 0.f;
    SafeInsets(info, surface.Scale(), hasDock, insetLeft, insetTop, insetRight, insetBottom);
    // Keep glass edge to edge. The grid, footer and hit boxes share the
    // usable safe area on all 4 edges, so controls never collide with any dock edge.
    height = std::max(100.f, fullHeight - insetBottom);
    D2D1_RECT_F shape = D2D1::RectF(0, 0, width, fullHeight);
    surface.SetGlassShape(shape, 0);
    if (bgMode == 2) {
        const ULONGLONG now = GetTickCount64();
        if (!wallpaper.valid || !EqualRect(&wallpaperMonitor, &monitor) || now - wallpaperReadAt > 10000) {
            wallpaper = Wallpaper::Read(monitor);
            wallpaperMonitor = monitor;
            wallpaperReadAt = now;
        }
        surface.SetBackdropHidden(true);
    } else {
        wallpaper = Wallpaper{};
        surface.SetBackdropHidden(false);
        surface.SetBackdropBlur(bgMode == 1 ? 20.f : -1.f);
    }
    surface.DrawPlate([&](ID2D1DeviceContext* context) { DrawBackdropPlate(context, shape, bgMode); });
    Arrange();
    elapsed = style::Animations() ? 0 : 1;
    Apply(style::Animations() ? 0 : 1);
    Render();
    surface.Show();
    SetWindowPos(surface.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(surface.Handle());
    admin::Front(surface.Handle());
    SetTimer(surface.Handle(), kRefresh, 700, nullptr);
    Animate();
}

void Overview::ReadDesktopPage() {
    desktops.clear();
    current = CurrentDesktop();
    for (const auto& id : Decode(Binary(kRoot, L"VirtualDesktopIDs"))) {
        Desktop page;
        page.id = id;
        page.name = DesktopName(id, desktops.size() + 1);
        desktops.push_back(page);
    }
    Com<com::VirtualDesktopManager> manager;
    CoCreateInstance(kManagerClass, nullptr, CLSCTX_INPROC_SERVER, kManagerId, reinterpret_cast<void**>(manager.Put()));
    HWND front = GetForegroundWindow();
    GUID active{};
    if (manager && Empty(current) && front && SUCCEEDED(manager->GetWindowDesktopId(front, &active))) current = active;
    if (desktops.empty()) {
        Desktop page;
        page.id = current;
        page.name = L"데스크톱 1";
        desktops.push_back(page);
    }
    for (const auto& window : ListAppWindows(true)) {
        GUID id{};
        if (!manager || FAILED(manager->GetWindowDesktopId(window.handle, &id)) || Empty(id)) {
            // Without the desktop manager everything shown is on the one desktop.
            if (!manager && desktops.size() == 1) desktops[0].windows.push_back(window);
            continue;
        }
        auto page = std::find_if(desktops.begin(), desktops.end(), [&](const Desktop& d) { return IsEqualGUID(d.id, id); });
        if (page == desktops.end()) {
            Desktop added;
            added.id = id;
            added.name = L"데스크톱 " + std::to_wstring(desktops.size() + 1);
            desktops.push_back(added);
            page = desktops.end() - 1;
        }
        page->windows.push_back(window);
    }
}

void Overview::Read() {
    ReadDesktopPage();
    selected = 0;
    for (size_t i = 0; i < desktops.size(); ++i)
        if (IsEqualGUID(desktops[i].id, current)) selected = int(i);
    pageStart = 0;
    // Pictures of desktops that are gone are dropped.
    pictures.erase(std::remove_if(pictures.begin(), pictures.end(),
                                  [&](const Picture& picture) {
                                      return std::none_of(desktops.begin(), desktops.end(), [&](const Desktop& d) { return IsEqualGUID(d.id, picture.id); });
                                  }),
                   pictures.end());
}

// A 360 wide copy of the monitor, kept for the desktop that is in front.
void Overview::Capture(const GUID& desktop, const RECT& area) {
    int w = area.right - area.left, h = area.bottom - area.top;
    if (Empty(desktop) || w < 64 || h < 64) return;
    constexpr int kWidth = 360;
    int tall = std::max(1, int(std::lround(kWidth * double(h) / w)));
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = kWidth;
    info.bmiHeader.biHeight = -tall;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap) {
        HGDIOBJ old = SelectObject(memory, bitmap);
        SetStretchBltMode(memory, HALFTONE);
        if (StretchBlt(memory, 0, 0, kWidth, tall, screen, area.left, area.top, w, h, SRCCOPY)) {
            auto found = std::find_if(pictures.begin(), pictures.end(), [&](const Picture& p) { return IsEqualGUID(p.id, desktop); });
            if (found == pictures.end()) {
                pictures.emplace_back();
                found = pictures.end() - 1;
            }
            found->id = desktop;
            found->width = kWidth;
            found->height = tall;
            GdiFlush();
            found->pixels.assign(static_cast<unsigned char*>(bits), static_cast<unsigned char*>(bits) + size_t(kWidth) * tall * 4);
            for (size_t i = 3; i < found->pixels.size(); i += 4) found->pixels[i] = 255;
        }
        SelectObject(memory, old);
        DeleteObject(bitmap);
    }
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
}

void Overview::Release() {
    for (auto& card : cards)
        if (card.thumbnail) DwmUnregisterThumbnail(card.thumbnail);
    cards.clear();
}

void Overview::Arrange() {
    Release();
    if (selected < 0 || selected >= int(desktops.size())) return;
    auto& windows = desktops[size_t(selected)].windows;
    windows.erase(std::remove_if(windows.begin(), windows.end(), [](const AppWindow& item) { return !IsWindow(item.handle); }), windows.end());
    if (pageStart >= int(windows.size())) pageStart = std::max(0, (int(windows.size()) - 1) / 12 * 12);
    const float contentLeft = ContentLeft(), contentTop = ContentTop();
    const float contentW = ContentWidth(), contentH = std::max(0.f, height - contentTop);
    float left = contentLeft + kSideMargin + kPadding, top = contentTop + kCardsTop;
    float w = contentW - 2 * (kSideMargin + kPadding), h = contentH - kCardsTop - kCaption - kPadding - kWorkBelow - kFooter - kBottomMargin - kSpare;
    std::vector<float> aspects;
    for (size_t i = size_t(pageStart); i < windows.size() && i < size_t(pageStart) + 12; ++i) aspects.push_back(AspectOf(windows[i].handle));
    if (w < 50 || h < 40) return;
    auto boxes = Pack(aspects, w, h);
    for (size_t n = 0; n < boxes.size(); ++n) {
        Card card;
        card.window = size_t(pageStart) + n;
        card.box = D2D1::RectF(left + boxes[n].x, top + kCaption + boxes[n].y, left + boxes[n].x + boxes[n].w, top + kCaption + boxes[n].y + boxes[n].h);
        card.close = D2D1::RectF(card.box.right - 9 - 24, card.box.top + 9 + 3, card.box.right - 9, card.box.top + 9 + 27);
        card.image = D2D1::RectF(card.box.left + 9, card.box.top + 39, card.box.right - 9, card.box.bottom - 9);
        const HWND source = windows[card.window].handle;
        if (FAILED(DwmRegisterThumbnail(surface.Handle(), source, &card.thumbnail))) {
            card.thumbnail = nullptr;
        } else {
            DwmQueryThumbnailSourceSize(card.thumbnail, &card.sourceSize);
            RECT client{};
            POINT point{};
            if (!IsIconic(source) && GetClientRect(source, &client) && ClientToScreen(source, &point)) {
                card.origin = RECT{point.x - monitor.left, point.y - monitor.top,
                                   point.x - monitor.left + client.right, point.y - monitor.top + client.bottom};
            }
        }
        cards.push_back(card);
    }
}

// The title row drops in from above and the buttons rise from below while the sheet fades (220 ms; the Fluid UI 300 ms
// on a soft spring with a longer travel); the thumbnails fade with it.
void Overview::Apply(double value) {
    double eased = style::Version() == 95 ? SwiftPosition(value) : style::FluidMotion() && !leaving ? SpringPosition(value, .82) : SpringPosition(value, 1);
    progress = std::clamp(leaving ? from * (1 - eased) : from + (1 - from) * eased, 0.0, 1.0);
    surface.SetPlateOpacity(float(progress));
    surface.SetBackdropOpacity(float(progress));
    const float chrome = style::Version() == 95 ? float(std::clamp((progress - .12) / .88, 0.0, 1.0)) : float(progress);
    surface.SetContentMotion(chrome, 1, .5f, .5f, 0);
    for (auto& card : cards) {
        PlaceThumbnail(card);
    }
}

void Overview::Animate() {
    FrameClock::Instance().Run(this, [this](double seconds) {
        double duration = style::Version() == 95 ? (leaving ? .3 : .42) : leaving ? .19 : style::FluidMotion() ? .3 : .22;
        elapsed = style::Animations() ? elapsed + seconds / duration : 1;
        Apply(std::min(1.0, elapsed));
        if (elapsed < 1) {
            Render();
            return true;
        }
        if (leaving) {
            leaving = false;
            Release();
            surface.Hide();
        } else {
            Render();
        }
        return false;
    });
}

void Overview::Dismiss() {
    if (!Visible()) return;
    KillTimer(surface.Handle(), kRefresh);
    from = progress;
    elapsed = 0;
    leaving = true;
    Animate();
}

void Overview::HideNow() {
    FrameClock::Instance().Stop(this);
    KillTimer(surface.Handle(), kRefresh);
    leaving = false;
    progress = 0;
    probing = false;
    Release();
    if (surface.Visible()) surface.Hide();
}

void Overview::DrawOverviewCard(auto& page, ID2D1DeviceContext*& context, auto& fill, auto& button, auto& icon) {
    // The workspace: caption, window pages, cards.
    const float contentLeft = ContentLeft(), contentRight = ContentRight(), contentTop = ContentTop();
    float left = contentLeft + kSideMargin + kPadding, top = contentTop + kCardsTop;
    float rightEdge = contentRight - kSideMargin - kPadding;
    int count = int(page.windows.size());
    draw::Label(context, page.name + L" · " + std::to_wstring(count) + L"개 창", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(left, top, (contentLeft + contentRight) / 2, top + 20), material::Text(), false);
    if (count > 12) {
        D2D1_RECT_F previous = D2D1::RectF(rightEdge - 66, top - 4, rightEdge - 36, top + 26);
        D2D1_RECT_F next = D2D1::RectF(rightEdge - 30, top - 4, rightEdge, top + 26);
        button(kPrevious, previous, 15, pageStart > 0);
        glyphs::Draw(context, "previous", material::Text(pageStart > 0 ? 1.f : .4f), D2D1::Point2F(previous.left + 15, top + 11), 14);
        button(kNext, next, 15, pageStart + 12 < count);
        glyphs::Draw(context, "next", material::Text(pageStart + 12 < count ? 1.f : .4f), D2D1::Point2F(next.left + 15, top + 11), 14);
    }
    if (!count)
        draw::Label(context, L"열려 있는 창이 없습니다", 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                    D2D1::RectF(contentLeft, (contentTop + height) / 2 - 12, contentRight, (contentTop + height) / 2 + 30), material::Text(), false);
    for (size_t i = 0; i < cards.size(); ++i) {
        const Card& card = cards[i];
        if (card.window >= page.windows.size()) continue;
        const AppWindow& item = page.windows[card.window];
        spots.push_back({card.box, kCard + int(i)});
        material::Film(context, card.box, 18, 1);
        if (hover == kCard + int(i)) fill(card.box, 18, 1, 1, 1, .08f);
        icon(item, card.box.left + 9, card.box.top + 9 + 5, 19);
        const bool low = item.handle && IsIconic(item.handle);
        // Minimized: the bar the previews and Alt+Tab use.
        if (low) fill(D2D1::RectF(card.box.left + 34, card.box.top + 25, card.box.left + 43, card.box.top + 27), 1, 1, 1, 1, .75f);
        draw::Label(context, item.title, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                    D2D1::RectF(card.box.left + 9 + (low ? 38 : 24), card.box.top + 9, card.box.right - 9 - 28, card.box.top + 39), material::Text(), false);
        spots.push_back({card.close, kClose + int(i)});
        if (hover == kClose + int(i)) fill(card.close, 12, 1, 1, 1, .14f);
        glyphs::Draw(context, "close", material::Text(), D2D1::Point2F((card.close.left + card.close.right) / 2, (card.close.top + card.close.bottom) / 2), 12);
        fill(card.image, 12, 0, 0, 0, 0x23 / 255.f);
        if (!card.thumbnail) icon(item, (card.image.left + card.image.right) / 2 - 19, (card.image.top + card.image.bottom) / 2 - 19, 38);
    }
}

void Overview::DrawWindowImage(ID2D1DeviceContext*& context, auto& brush, auto& fill, auto& icon, float& middle,
    float& stripLeft, float& stripRight, auto& widths, float& x, size_t& index) {
    D2D1_RECT_F box = D2D1::RectF(x + 4, middle - 59, x + 4 + widths[index], middle + 59);
    bool chosen = int(index) == selected;
    fill(box, 18, 1, 1, 1, chosen ? 0x42 / 255.f : 0x12 / 255.f);
    if (hover == kDesktop + int(index) && !chosen) fill(box, 18, 1, 1, 1, .08f);
    if (chosen) {
        brush->SetColor(D2D1::ColorF(colour::kWhite, 0xB0 / 255.f));
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left + .5f, box.top + .5f, box.right - .5f, box.bottom - .5f), 18, 18), brush.Get(), 1);
    }
    if (box.right > stripLeft && box.left < stripRight)
        spots.push_back({D2D1::RectF(std::max(box.left, stripLeft), box.top, std::min(box.right, stripRight), box.bottom), kDesktop + int(index)});
    D2D1_RECT_F image = D2D1::RectF(box.left + 7, box.top + 7, box.right - 7, box.top + 93);
    fill(image, 10, 0x86 / 255.f, 0x97 / 255.f, 0x9C / 255.f, 0x25 / 255.f);
    auto picture = std::find_if(pictures.begin(), pictures.end(), [&](const Picture& p) { return IsEqualGUID(p.id, desktops[index].id); });
    Com<ID2D1Bitmap> bitmap;
    if (picture != pictures.end()) {
        D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        context->CreateBitmap(D2D1::SizeU(picture->width, picture->height), picture->pixels.data(), picture->width * 4, &properties, bitmap.Put());
    }
    if (bitmap) {
        draw::Cover(context, bitmap.Get(), image, 10);
    } else {
        // A desktop not yet seen in front shows its apps instead.
        size_t shown = std::min<size_t>(3, desktops[index].windows.size());
        float start = (image.left + image.right) / 2 - shown * 34.f / 2;
        for (size_t n = 0; n < shown; ++n) icon(desktops[index].windows[n], start + n * 34 + 4, (image.top + image.bottom) / 2 - 13, 26);
    }
    // The name and how many windows are there.
    const size_t open = desktops[index].windows.size();
    draw::Label(context, open ? desktops[index].name + L" · " + std::to_wstring(open) : desktops[index].name, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                D2D1::RectF(box.left + 4, box.top + 97, box.right - 4, box.top + 112), material::Text(), false);
    x += widths[index] + 8;
}

void Overview::DrawDesktopStrip(float& away, ID2D1DeviceContext*& context, auto& brush, auto& fill, auto& button, auto& icon) {
    // Header: previous, the desktops, new desktop.
    const float contentLeft = ContentLeft(), contentRight = ContentRight(), contentTop = ContentTop();
    float middle = contentTop + kTopMargin - away + kHeader / 2;
    D2D1_RECT_F back = D2D1::RectF(contentLeft + kSideMargin + 12, middle - 20, contentLeft + kSideMargin + 52, middle + 20);
    button(kBack, back, 20, selected > 0);
    glyphs::Draw(context, "previous", material::Text(selected > 0 ? 1.f : .4f), D2D1::Point2F(back.left + 20, middle), 18);
    D2D1_RECT_F add = D2D1::RectF(contentRight - kSideMargin - 52, middle - 20, contentRight - kSideMargin - 12, middle + 20);
    button(kAdd, add, 20, true);
    draw::Label(context, L"+", 25, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, Offset(add, -2), material::Text(), false);

    float stripLeft = contentLeft + kSideMargin + 64, stripRight = contentRight - kSideMargin - 64, total = 0;
    std::vector<float> widths;
    for (const auto& desktop : desktops) {
        auto picture = std::find_if(pictures.begin(), pictures.end(), [&](const Picture& p) { return IsEqualGUID(p.id, desktop.id); });
        float thumb = picture != pictures.end() ? std::round(86.f * picture->width / picture->height) : 152;
        widths.push_back(thumb + 14);
        total += thumb + 14 + 8;
    }
    float visible = stripRight - stripLeft;
    // A strip wider than its place scrolls to keep the chosen desktop in view.
    float x = total <= visible ? stripLeft + (visible - total) / 2 : stripLeft;
    if (total > visible) {
        float before = 0;
        for (int i = 0; i < selected; ++i) before += widths[size_t(i)] + 8;
        x -= std::clamp(before + widths[size_t(selected)] / 2 - visible / 2, 0.f, total - visible);
    }
    context->PushAxisAlignedClip(D2D1::RectF(stripLeft, contentTop, stripRight, contentTop + kTopMargin + kHeader + 20), D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i = 0; i < desktops.size(); ++i) {
        DrawWindowImage(context, brush, fill, icon, middle, stripLeft, stripRight, widths, x, i);
    }
    context->PopAxisAlignedClip();
}

void Overview::DrawOverviewAction(float& away, ID2D1DeviceContext*& context, auto& button) {
    // Footer: close desktop, switch, close.
    const float contentLeft = ContentLeft(), contentRight = ContentRight();
    float low = height - kBottomMargin - 40 + away;
    auto action = [&](int id, float x0, const wchar_t* text, bool enabled) {
        float w = draw::TextWidth(text, 13, DWRITE_FONT_WEIGHT_NORMAL) + 36;
        if (x0 < 0) x0 = (contentLeft + contentRight) / 2 - w / 2;
        else if (id == kDismiss) x0 = contentRight - kSideMargin - w;
        else x0 = contentLeft + x0;
        D2D1_RECT_F box = D2D1::RectF(x0, low, x0 + w, low + 36);
        button(id, box, 18, enabled);
        draw::Label(context, text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, box, material::Text(enabled ? 1.f : .4f), false);
    };
    action(kRemove, kSideMargin, L"데스크톱 닫기", desktops.size() > 1);
    action(kSwitch, -1, L"이 데스크톱으로 전환", true);
    action(kDismiss, 0, L"닫기", true);
}

void Overview::Render() {
    if (selected < 0 || selected >= int(desktops.size())) return;
    spots.clear();
    const Desktop& page = desktops[size_t(selected)];
    // The header drops from above, the footer rises from below.
    float travel = style::FluidMotion() ? 22.f : 12.f, away = travel * float(1 - progress);
    surface.Draw([&](ID2D1DeviceContext* context) {
        context->Clear(D2D1::ColorF(colour::kBlack, 0));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack, 0.f), brush.Put());
        if (!brush) return;
        float scale = surface.Scale();
        auto fill = [&](const D2D1_RECT_F& box, float radius, float r, float g, float b, float a) {
            brush->SetColor(D2D1::ColorF(r, g, b, a));
            context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
        };
        auto button = [&](int id, const D2D1_RECT_F& box, float radius, bool enabled) {
            if (enabled) spots.push_back({box, id});
            material::Card(context, box, radius, enabled ? 1.f : .4f);
            if (enabled && hover == id) fill(box, radius, 1, 1, 1, down == id ? .16f : .08f);
        };
        auto icon = [&](const AppWindow& window, float x, float y, float size) {
            if (auto* bitmap = Icons::Get(context, Source(window), int(size * scale + .5f), Identity(window)))
                context->DrawBitmap(bitmap, D2D1::RectF(x, y, x + size, y + size), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        };

        DrawDesktopStrip(away, context, brush, fill, button, icon);

        DrawOverviewCard(page, context, fill, button, icon);

        DrawOverviewAction(away, context, button);
    });
}

void Overview::Select(int index) {
    if (leaving || index < 0 || index >= int(desktops.size()) || index == selected) return;
    selected = index;
    pageStart = 0;
    Arrange();
    Apply(1);
    Render();
}

void Overview::ChangePage(int direction) {
    if (leaving || selected >= int(desktops.size())) return;
    int count = int(desktops[size_t(selected)].windows.size());
    int next = std::clamp(pageStart + direction * 12, 0, std::max(0, (count - 1) / 12 * 12));
    if (next == pageStart) return;
    pageStart = next;
    Arrange();
    Apply(1);
    Render();
}

void Overview::ExecuteDesktopCommand(const int& operation, const HWND& window, const GUID& target, const bool& single,
    const int& wait) {
    Sleep(DWORD(wait));
    auto held = [] {
        for (int key : {VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN})
            if (GetAsyncKeyState(key) & 0x8000) return true;
        return false;
    };
    for (int i = 0; i < 50 && held(); ++i) Sleep(20);
    if (held()) return;
    if (operation == 1) {
        StartKey::DesktopChord('D');
        return;
    }
    auto order = Decode(Binary(kRoot, L"VirtualDesktopIDs"));
    GUID now = CurrentDesktop();
    int a = -1, b = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (IsEqualGUID(order[i], now)) a = int(i);
        if (IsEqualGUID(order[i], target)) b = int(i);
    }
    if (a < 0 || b < 0) {
        if (!(operation == 0 && single)) return;
        a = b = 0;
    }
    for (int i = 0; i < std::abs(b - a); ++i) {
        if (!StartKey::DesktopChord(b < a ? VK_LEFT : VK_RIGHT)) return;
        Sleep(140);
    }
    if (operation == 2) {
        StartKey::DesktopChord(VK_F4);
    } else if (window && IsWindow(window)) {
        ActivateWindow(window);
    }
}

void Overview::Execute(int operation, HWND window) {
    if (!Visible() || selected >= int(desktops.size())) return;
    GUID target = desktops[size_t(selected)].id;
    bool single = desktops.size() == 1;
    Dismiss();
    if (probing) return;
    int wait = style::Animations() ? 200 : 30;
    // SystemPanels.DesktopCommand, off the UI thread: wait out held modifiers, step to the desktop, then the command.
    background::Run("Overview.Execute", [operation, window, target, single, wait] {
        ExecuteDesktopCommand(operation, window, target, single, wait);
    });
}

int Overview::HitTest(float x, float y) const {
    if (style::Version() == 95 && (leaving || progress < .985)) {
        return kNone;
    }
    // Later spots lie over earlier ones (a card's close key over the card).
    for (auto spot = spots.rbegin(); spot != spots.rend(); ++spot)
        if (x >= spot->first.left && x < spot->first.right && y >= spot->first.top && y < spot->first.bottom) return spot->second;
    return kNone;
}

void Overview::SelectWindowCard(int& hit) {
    size_t card = size_t(hit - kClose);
    if (card < cards.size() && selected < int(desktops.size())) {
        auto& windows = desktops[size_t(selected)].windows;
        if (cards[card].window < windows.size()) {
            admin::Close(windows[cards[card].window].handle);
            windows.erase(windows.begin() + cards[card].window);
            Arrange();
            Apply(1);
            Render();
        }
    }
}

bool Overview::ActivateOverviewHit(LRESULT& result, float& x, float& y) {
    result = 0;
    if (leaving) return true;
    int hit = HitTest(x, y);
    down = kNone;
    if (hit == kNone) {
        Dismiss();
    } else if (hit == kBack) {
        Select(selected - 1);
    } else if (hit == kAdd) {
        Execute(1);
    } else if (hit == kPrevious) {
        ChangePage(-1);
    } else if (hit == kNext) {
        ChangePage(1);
    } else if (hit == kDismiss) {
        Dismiss();
    } else if (hit == kSwitch) {
        Execute(0);
    } else if (hit == kRemove) {
        Execute(2);
    } else if (hit >= kClose) {
        SelectWindowCard(hit);
    } else if (hit >= kCard) {
        size_t card = size_t(hit - kCard);
        if (card < cards.size() && selected < int(desktops.size()) && cards[card].window < desktops[size_t(selected)].windows.size())
            Execute(0, desktops[size_t(selected)].windows[cards[card].window].handle);
    } else if (hit >= kDesktop) {
        // A second click on the chosen desktop (the C# double click) switches to it.
        if (hit - kDesktop == selected) Execute(0);
        else Select(hit - kDesktop);
    }
    return true;
}

bool Overview::TrackOverviewHit(float& x, float& y) {
    if (!tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
        TrackMouseEvent(&track);
        tracking = true;
    }
    int hit = HitTest(x, y);
    if (hit != hover) {
        hover = hit;
        Render();
    }
    return true;
}

bool Overview::MoveWindowSelection(WPARAM& wParam) {
    if (wParam != kRefresh) return false;
    if (!Visible() || selected >= int(desktops.size())) return true;
    const auto& windows = desktops[size_t(selected)].windows;
    if (std::any_of(windows.begin(), windows.end(), [](const AppWindow& item) { return !IsWindow(item.handle); })) {
        Arrange();
        Apply(1);
        Render();
    }
    return true;
}

std::optional<bool> Overview::DispatchOverviewInput(UINT& message, WPARAM& wParam, LRESULT& result, float& x, float& y) {
    switch (message) {
    case WM_TIMER: {
        return MoveWindowSelection(wParam);
    }
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) Dismiss();
        else if (wParam == VK_LEFT) Select(selected - 1);
        else if (wParam == VK_RIGHT) Select(selected + 1);
        else if (wParam == VK_RETURN) Execute(0);
        else if ((wParam >= '1' && wParam <= '9') || (wParam >= VK_NUMPAD1 && wParam <= VK_NUMPAD9)) {
            // As a click on the strip: the number chooses the desktop, again switches to it.
            const int index = int(wParam) - (wParam >= VK_NUMPAD1 ? VK_NUMPAD1 : '1');
            if (index == selected) Execute(0);
            else Select(index);
        }
        result = 0;
        return true;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && !probing) Dismiss();
        return false;
    case WM_MOUSEMOVE: {
        return TrackOverviewHit(x, y);
    }
    case WM_MOUSELEAVE:
        tracking = false;
        hover = down = kNone;
        Render();
        return true;
    case WM_LBUTTONDOWN:
        down = HitTest(x, y);
        Render();
        result = 0;
        return true;
    }
    return std::nullopt;
}

bool Overview::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    if (auto handled = DispatchOverviewInput(message, w, result, x, y)) return *handled;
    switch (message) {
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONUP: {
        return ActivateOverviewHit(result, x, y);
    }
    case WM_MBUTTONUP: {
        int hit = HitTest(x, y);
        if (hit >= kCard && hit < kClose) hit += kClose - kCard;
        if (hit >= kClose) SelectWindowCard(hit);
        result = 0;
        return true;
    }
    case WM_MOUSEWHEEL:
        ChangePage(GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1);
        result = 0;
        return true;
    default:
        return false;
    }
}

}  // namespace otb
