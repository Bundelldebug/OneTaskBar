#include "island/Island.h"
#include "shell/Icons.h"
#include "ui/Glyphs.h"
#include "ui/Draw.h"

#include <windowsx.h>

#include <algorithm>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "system/AudioWatcher.h"
#include "ui/Shapes.h"
#include "ui/Text.h"
#include "ui/ArtworkPalette.h"
#include "core/Json.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "ui/FluidLook.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {

namespace {
// DIPs. The host is as large as the open card; only the shape takes the pointer.
constexpr float kHostWidth = 360, kHostHeight = 244, kTopInset = 2, kHeight = 22;
constexpr float kIdleWidth = 44, kBarsWidth = 88, kMediaWidth = 164, kWideWidth = 208, kCardWidth = 360, kCardHeight = 204;
constexpr float kNoticeHeight = 156;
constexpr UINT_PTR kExpiry = 1, kBars = 2;
constexpr float kSatelliteGap = 5;
constexpr UINT kCollapseMessage = WM_APP + 51;
Island* hooked = nullptr;

D2D1_RECT_F Mix(const D2D1_RECT_F& a, const D2D1_RECT_F& b, float k) {
    return D2D1::RectF(a.left + (b.left - a.left) * k, a.top + (b.top - a.top) * k, a.right + (b.right - a.right) * k,
                       a.bottom + (b.bottom - a.bottom) * k);
}

D2D1_RECT_F Union(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
    return D2D1::RectF(std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom));
}

bool Inside(const D2D1_RECT_F& box, float x, float y) { return x >= box.left && x < box.right && y >= box.top && y < box.bottom; }

D2D1_COLOR_F Color(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }

int BatteryPercent() {
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status) || status.BatteryLifePercent > 100) return -1;
    return status.BatteryLifePercent;
}

// Card controls, in card coordinates.
D2D1_RECT_F PreviousBox(const D2D1_RECT_F& card) { float c = (card.left + card.right) / 2; return D2D1::RectF(c - 94, card.top + 122, c - 46, card.top + 170); }
D2D1_RECT_F PlayBox(const D2D1_RECT_F& card) { float c = (card.left + card.right) / 2; return D2D1::RectF(c - 26, card.top + 120, c + 26, card.top + 172); }
D2D1_RECT_F NextBox(const D2D1_RECT_F& card) { float c = (card.left + card.right) / 2; return D2D1::RectF(c + 46, card.top + 122, c + 94, card.top + 170); }

// The cover cut to a squircle: a bitmap brush filling the squircle geometry.
void DrawCover(ID2D1DeviceContext* context, ID2D1Bitmap* bitmap, const D2D1_RECT_F& box, float radius, float alpha) {
    auto shape = Squircle(box, radius);
    if (!shape) return;
    if (!bitmap) {
        Com<ID2D1SolidColorBrush> blank;
        context->CreateSolidColorBrush(Color(0x3A3F4A, alpha), blank.Put());
        context->FillGeometry(shape.Get(), blank.Get());
        return;
    }
    auto size = bitmap->GetSize();
    Com<ID2D1BitmapBrush> brush;
    if (FAILED(context->CreateBitmapBrush(bitmap, brush.Put()))) return;
    float sx = (box.right - box.left) / size.width, sy = (box.bottom - box.top) / size.height;
    brush->SetTransform(D2D1::Matrix3x2F::Scale(sx, sy) * D2D1::Matrix3x2F::Translation(box.left, box.top));
    brush->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    brush->SetOpacity(alpha);
    context->FillGeometry(shape.Get(), brush.Get());
}
}  // namespace

Island::Island() : surface(L"One TaskBar · Native island", false, true) {
    spring.omega = 34;
    spring.damping = .86;
    spring.Reset(1);
    ReadStyle();
    PlaceHost();
    current = from = to = TargetShape(Kind::Idle);
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    surface.SetInputArea(current);
    surface.Show();
    Render();
    audio.reset(new AudioWatcher(surface.Handle()));
    session.reset(new MediaSession(surface.Handle()));
    power = RegisterPowerSettingNotification(surface.Handle(), &GUID_ACDC_POWER_SOURCE, DEVICE_NOTIFY_WINDOW_HANDLE);
}

Island::~Island() {
    FrameClock::Instance().Stop(this);
    if (outside) UnhookWindowsHookEx(outside);
    hooked = nullptr;
    if (power) UnregisterPowerSettingNotification(power);
    session.reset();
}

void Island::PlaceHost() {
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float scale = surface.Scale();
    int width = int(kHostWidth * scale + .5f), height = int(kHostHeight * scale + .5f);
    int x = info.rcMonitor.left + (info.rcMonitor.right - info.rcMonitor.left - width) / 2;
    surface.Place(x, info.rcMonitor.top, width, height);
}

D2D1_RECT_F Island::TargetShape(Kind kind) const {
    float width = kind == Kind::Idle ? kIdleWidth : kind == Kind::Media ? (squircle ? kMediaWidth : kBarsWidth) : kind == Kind::Card || kind == Kind::Notice ? kCardWidth : kWideWidth;
    float height = kind == Kind::Card ? kCardHeight : kind == Kind::Notice ? kNoticeHeight : kHeight;
    float left = (kHostWidth - width) / 2;
    return D2D1::RectF(left, kTopInset, left + width, kTopInset + height);
}

bool Island::FlightTarget(HMONITOR on, RECT& rect) const {
    if (content.kind != Kind::Media || !IsWindowVisible(surface.Handle())) return false;
    if (on && MonitorFromWindow(surface.Handle(), MONITOR_DEFAULTTONEAREST) != on) return false;
    RECT window{};
    GetWindowRect(surface.Handle(), &window);
    float s = surface.Scale();
    D2D1_RECT_F shape = TargetShape(Kind::Media);
    rect.left = window.left + LONG(shape.left * s + .5f);
    rect.top = window.top + LONG(shape.top * s + .5f);
    rect.right = window.left + LONG(shape.right * s + .5f);
    rect.bottom = window.top + LONG(shape.bottom * s + .5f);
    return true;
}

void Island::ReadStyle() { squircle = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["SquircleIsland"].Bool(false); }

bool Island::Dressed() const { return style::Fluid() && !squircle; }

void Island::Refresh() {
    bool before = squircle;
    ReadStyle();
    if (before != squircle) {
        satellite = satelliteLeaving = false;
        from = current = to = TargetShape(content.kind);
        surface.SetInputArea(to);
    }
    UpdateBars();
    Render();
}

void Island::UpdateBars() {
    bool want = !squircle && content.kind == Kind::Media && media.playing && style::Animations();
    if (want == barsRunning) return;
    barsRunning = want;
    // Endless decoration: thirty frames a second look the same and cost far less.
    if (want)
        SetTimer(surface.Handle(), kBars, 33, nullptr);
    else
        KillTimer(surface.Handle(), kBars);
}

D2D1_RECT_F Island::SatelliteBox(const D2D1_RECT_F& main) const {
    float left = main.left - kSatelliteGap - kHeight;
    return D2D1::RectF(left, kTopInset, left + kHeight, kTopInset + kHeight);
}

Island::Content Island::Resting() const {
    Content resting;
    if (media.active && !media.title.empty()) resting.kind = Kind::Media;
    return resting;
}

bool Island::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    switch (message) {
    case AudioWatcher::kVolumeMessage:
        ShowVolume(int(w), l != 0);
        return true;
    case AudioWatcher::kDeviceMessage:
        if (audio) audio->Rebind();
        return true;
    case MediaSession::kMediaMessage: {
        MSG pending;
        while (PeekMessageW(&pending, surface.Handle(), MediaSession::kMediaMessage, MediaSession::kMediaMessage, PM_REMOVE)) {}
        std::wstring before = media.title;
        media = session->Read();
        // A new track arrives afresh in the Fluid UI.
        if (Dressed() && media.title != before && (content.kind == Kind::Media || content.kind == Kind::Card)) {
            contentAge = 0;
            FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
        }
        Log("media", std::string(media.active ? "active " : "none ") + Narrow(media.appId) + (media.playing ? " playing \"" : " \"") +
                         Narrow(media.title) + "\"" + (media.cover ? " cover" : ""));
        if (!media.active && content.kind == Kind::Card) SetExpanded(false);
        // Only a resting island changes shape for the media; a moment of volume or charge keeps its place.
        if (content.kind == Kind::Idle || content.kind == Kind::Media) Present(Resting(), 0);
        else Render();
        UpdateBars();
        return true;
    }
    case WM_POWERBROADCAST:
        if (w == PBT_POWERSETTINGCHANGE) {
            auto* setting = reinterpret_cast<POWERBROADCAST_SETTING*>(l);
            if (setting && setting->PowerSetting == GUID_ACDC_POWER_SOURCE && setting->DataLength >= sizeof(DWORD)) {
                bool ac = *reinterpret_cast<DWORD*>(setting->Data) == 0;
                // The first notice only reports the current source; a change to AC after it is a plug-in.
                if (powerSeen && ac && !onAc) ShowCharge(BatteryPercent());
                powerSeen = true;
                onAc = ac;
            }
        }
        result = TRUE;
        return true;
    case WM_TIMER:
        if (w == kBars) {
            // Nothing to draw while a fullscreen window has the island hidden.
            if (IsWindowVisible(surface.Handle()) && !FrameClock::Instance().Running(this)) Render();
            return true;
        }
        if (w == kExpiry) {
            KillTimer(surface.Handle(), kExpiry);
            if (content.kind == Kind::Notice) {
                // The pointer on the card keeps it.
                POINT at;
                RECT window;
                GetCursorPos(&at);
                GetWindowRect(surface.Handle(), &window);
                float scale = surface.Scale();
                if (Inside(to, (at.x - window.left) / scale, (at.y - window.top) / scale)) {
                    SetTimer(surface.Handle(), kExpiry, 2000, nullptr);
                    return true;
                }
                Present(Resting(), 0);
            }
            if (content.kind == Kind::Volume || content.kind == Kind::Charge) Present(Resting(), 0);
        }
        return true;
    case WM_LBUTTONUP: {
        float scale = surface.Scale();
        Press(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale);
        return true;
    }
    case kCollapseMessage:
        SetExpanded(false);
        return true;
    case WM_DISPLAYCHANGE:
        PlaceHost();
        Render();
        return false;
    case WM_CLOSE:
        PostQuitMessage(0);
        return true;
    default:
        return false;
    }
}

void Island::ProbeMedia(const MediaSession::State& sample) {
    media = sample;
    media.version = coverVersion + 1;
    Present(Resting(), 0);
    UpdateBars();
}

void Island::ShowVolume(int volume, bool muted) {
    if (content.kind == Kind::Card) return;  // the open card is not interrupted
    Present(Content{Kind::Volume, std::clamp(volume, 0, 100), muted}, 1600);
}

void Island::ShowCharge(int percent) {
    if (content.kind == Kind::Card) return;
    Present(Content{Kind::Charge, percent, false}, 3000);
}

void Island::SetExpanded(bool expanded) {
    if (expanded == (content.kind == Kind::Card)) return;
    if (expanded && !media.active) return;
    if (expanded) {
        Present(Content{Kind::Card, 0, false}, 0);
        // A press anywhere outside the card closes it; the hook lives only while the card is open.
        hooked = this;
        outside = SetWindowsHookExW(WH_MOUSE_LL, &Island::OutsideHook, GetModuleHandleW(nullptr), 0);
    } else {
        if (outside) UnhookWindowsHookEx(outside);
        outside = nullptr;
        hooked = nullptr;
        Present(Resting(), 0);
    }
}

LRESULT CALLBACK Island::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        RECT window;
        GetWindowRect(hooked->surface.Handle(), &window);
        float scale = hooked->surface.Scale();
        float x = (data->pt.x - window.left) / scale, y = (data->pt.y - window.top) / scale;
        if (!Inside(hooked->to, x, y)) PostMessageW(hooked->surface.Handle(), kCollapseMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

bool Island::ShowNotice(const NotificationFeed::Item& item, std::function<void(const NotificationFeed::Item&)> open) {
    if (content.kind == Kind::Card || !IsWindowVisible(surface.Handle())) return false;
    notice = item;
    openNotice = std::move(open);
    bool shown = content.kind == Kind::Notice;
    Present(Content{Kind::Notice, 0, false}, 7000);
    if (shown) Render();
    return true;
}

void Island::Press(float x, float y) {
    if (content.kind == Kind::Notice) {
        // The chevron at the top right folds it; anywhere else opens the sender.
        bool fold = x >= to.right - 40 && y < to.top + 28;
        auto open = openNotice;
        NotificationFeed::Item item = notice;
        KillTimer(surface.Handle(), kExpiry);
        Present(Resting(), 0);
        if (!fold && open) open(item);
        return;
    }
    if (content.kind == Kind::Media) {
        SetExpanded(true);
        return;
    }
    if (content.kind != Kind::Card || !session) return;
    if (Inside(PreviousBox(to), x, y)) session->Previous();
    else if (Inside(PlayBox(to), x, y)) session->PlayPause();
    else if (Inside(NextBox(to), x, y)) session->Next();
    else if (y < to.top + 110) SetExpanded(false);  // the upper part of the card folds it back
}

void Island::Present(const Content& next, UINT holdMilliseconds) {
    bool sameKind = next.kind == content.kind;
    content = next;
    if (holdMilliseconds) SetTimer(surface.Handle(), kExpiry, holdMilliseconds, nullptr);
    // Charging over music: the music moves into the small island on the left, and comes back afterwards.
    bool second = squircle && next.kind == Kind::Charge && media.active && style::Animations();
    satelliteLeaving = satellite && !second && !sameKind;
    satellite = second;
    if (!sameKind) {
        // The words leave at once; the shape moves from wherever it is now.
        contentAge = 0;
        from = current;
        to = TargetShape(next.kind);
        spring.Reset(0);
        spring.Target(1);
        surface.SetInputArea(satellite ? Union(Union(from, to), SatelliteBox(to)) : Union(from, to));
        UpdateBars();
        if (!style::Animations()) {
            spring.Reset(1);
            current = to;
            contentAge = 10;
            surface.SetInputArea(to);
            Render();
            return;
        }
        FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
    } else {
        Render();
    }
}

bool Island::Step(double seconds) {
    spring.Step(seconds);
    contentAge += seconds;
    current = Mix(from, to, float(spring.Value()));
    LARGE_INTEGER a, b, frequency;
    QueryPerformanceCounter(&a);
    Render();
    QueryPerformanceCounter(&b);
    QueryPerformanceFrequency(&frequency);
    renderMs += double(b.QuadPart - a.QuadPart) * 1000 / double(frequency.QuadPart);
    ++renderCount;
    bool settled = spring.AtRest() && contentAge > (Dressed() ? .95 : satellite || satelliteLeaving ? .4 : .34);
    if (settled) {
        satelliteLeaving = false;
        surface.SetInputArea(satellite ? Union(to, SatelliteBox(to)) : to);
        Log("island", "motion frames=" + std::to_string(renderCount) + " avg render ms=" + std::to_string(renderMs / renderCount));
        renderMs = 0;
        renderCount = 0;
    }
    return !settled;
}

ID2D1Bitmap* Island::Cover(ID2D1DeviceContext* context) {
    if (coverVersion != media.version) {
        coverVersion = media.version;
        cover.Reset();
        if (media.cover) context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, cover.Put());
    }
    return cover.Get();
}

void Island::DrawArrival(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float corner) {
    if (!Dressed() || contentAge >= .62) return;
    D2D1_POINT_2F centre = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    float ring = std::min(12.f, (box.bottom - box.top) * .34f), turn = float(contentAge) * 2.6f;
    if (contentAge < .2) {
        fluid_look::Hollow(context, box, corner);
        fluid_look::Orb(context, centre, ring, turn, float(std::clamp(contentAge / .08, 0.0, 1.0)));
        return;
    }
    double p = std::clamp((contentAge - .2) / .42, 0.0, 1.0);
    fluid_look::Morph(context, centre, ring, box, corner, float(SpringPosition(p, .72)), float(p), turn, true);
}

void Island::Arriving(ID2D1DeviceContext* context, const D2D1_RECT_F& area, double from, const std::function<void()>& body) {
    double t = std::clamp((contentAge - from) / .4, 0.0, 1.0);
    if (Dressed() && t < 1) fluid_look::Reveal(context, area, float(t * t * (3 - 2 * t)), body);
    else body();
}

D2D1_COLOR_F Island::CoverRim(float alpha) {
    if (rimVersion != media.version) {
        rimVersion = media.version;
        rim = media.cover ? ArtworkPalette::Read(media.cover.Get()).dominant : D2D1::ColorF(0x9A9AA0);
    }
    D2D1_COLOR_F tint = rim;
    tint.a = alpha;
    return tint;
}

void Island::DrawBars(ID2D1DeviceContext* context, float centre, float alpha) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Color(0xFFFFFF, alpha), brush.Put());
    if (!brush) return;
    double now = double(GetTickCount64());
    float middle = (current.top + current.bottom) / 2, x = centre - 8.8f;
    for (int i = 0; i < 4; ++i) {
        // Each bar runs between its low point and full height at its own pace, as IslandActivity.
        double low = .25 + i * .06, span = 350 + i * 65, scale = .3 + i * .12;
        if (barsRunning) {
            double phase = std::fmod(now - i * 80, span * 2) / span;
            scale = low + (1 - low) * (phase < 1 ? phase : 2 - phase);
        }
        float half = float(7 * scale), left = x + i * 4.4f + 1;
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, middle - half, left + 2.4f, middle + half), 1.2f, 1.2f), brush.Get());
    }
}

void Island::DrawSatellite(ID2D1DeviceContext* context) {
    if (!satellite && !satelliteLeaving) return;
    // It splits out from under the pill's left end with a little give, and slips back into it.
    double t = std::clamp(contentAge / (satellite ? .38 : .26), 0.0, 1.0);
    double out = satellite ? SpringPosition(t, .72) : 1 - t * t * t;
    float alpha = float(std::clamp(satellite ? contentAge / .16 : 1 - t, 0.0, 1.0));
    if (alpha <= 0) return;
    D2D1_RECT_F box = SatelliteBox(current);
    float tuck = float((kHeight + kSatelliteGap) * (1 - out));
    box.left += tuck;
    box.right += tuck;
    auto shape = Squircle(box, kHeight / 2);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Color(0x000000, alpha), brush.Put());
    if (!shape || !brush) return;
    context->FillGeometry(shape.Get(), brush.Get());
    DrawCover(context, Cover(context), D2D1::RectF(box.left + 3, box.top + 3, box.right - 3, box.bottom - 3), 8, alpha);
}

void Island::Render() {
    bool fluid = Dressed();
    bool card = content.kind == Kind::Card || content.kind == Kind::Notice;
    float half = (current.bottom - current.top) / 2;
    float radius = std::min(card ? (fluid ? 36.f : squircle ? 34.f : 29.f) : half, half);
    // The island is black in every version. The Fluid UI gives it a capsule outline with the iridescent rim, its
    // colours going round as the shape moves; that sits on the plate, so the arriving ring can open onto the black.
    surface.SetBackdropHidden(true);
    auto base = [&](ID2D1DeviceContext* context) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Color(0x000000), brush.Put());
        if (!brush) return;
        if (fluid) {
            context->FillRoundedRectangle(D2D1::RoundedRect(current, radius, radius), brush.Get());
            fluid_look::Rim(context, current, radius, 1.1f, (current.right - current.left) * .002f, content.kind == Kind::Idle ? .45f : .8f);
            return;
        }
        if (!squircle) {
            context->FillRoundedRectangle(D2D1::RoundedRect(current, radius, radius), brush.Get());
            return;
        }
        DrawSatellite(context);
        auto shape = Squircle(current, radius);
        if (!shape) return;
        context->FillGeometry(shape.Get(), brush.Get());
        // The rim takes the cover's colour; charging is green, everything else a faint white.
        bool music = media.active && (content.kind == Kind::Media || content.kind == Kind::Card);
        brush->SetColor(content.kind == Kind::Charge ? Color(0x34C759, .56f) : music ? CoverRim(content.kind == Kind::Card ? .44f : .78f) : Color(0xFFFFFF, .17f));
        context->DrawGeometry(shape.Get(), brush.Get(), 1.f);
    };
    if (fluid) {
        surface.DrawPlate(base);
        plated = true;
    } else if (plated) {
        surface.DrawPlate([](ID2D1DeviceContext*) {});
        plated = false;
    }
    surface.Draw([&](ID2D1DeviceContext* context) {
        if (!fluid) base(context);
        if (content.kind == Kind::Idle) return;
        // The content waits until the shape is most of the way there, then fades in (120 ms delay, 200 ms fade). The
        // Fluid UI shows it at once through its own arrival.
        float alpha = fluid ? 1.f : float(std::clamp((contentAge - 0.12) / 0.2, 0.0, 1.0));
        if (alpha <= 0) return;
        if (content.kind == Kind::Notice) DrawNotice(context, alpha);
        else if (card) DrawCard(context, alpha);
        else DrawPill(context, alpha);
        if (fluid && contentAge > .15 && contentAge < .9) fluid_look::Sweep(context, current, radius, float((contentAge - .15) / .75));
    });
}

void Island::DrawPill(ID2D1DeviceContext* context, float alpha) {
    float top = current.top, height = current.bottom - current.top;
    D2D1_RECT_F tile = D2D1::RectF(current.left + 2, top + (height - 18) / 2, current.left + 20, top + (height + 18) / 2);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Color(0xFFFFFF, alpha), brush.Put());
    if (!squircle) {
        float middle = top + height / 2;
        if (content.kind == Kind::Media) {
            D2D1_RECT_F art = D2D1::RectF(current.left + 11, middle - 8, current.left + 27, middle + 8);
            auto* bitmap = Cover(context);
            Com<ID2D1BitmapBrush> picture;
            if (bitmap && SUCCEEDED(context->CreateBitmapBrush(bitmap, picture.Put()))) {
                auto size = bitmap->GetSize();
                picture->SetTransform(D2D1::Matrix3x2F::Scale(16 / size.width, 16 / size.height) * D2D1::Matrix3x2F::Translation(art.left, art.top));
                picture->SetOpacity(alpha);
                context->FillRoundedRectangle(D2D1::RoundedRect(art, 5, 5), picture.Get());
            }
            DrawBars(context, current.right - 19, alpha);
            DrawArrival(context, art, 5);
            return;
        }
        const wchar_t* sign = content.kind == Kind::Charge ? L"\xEA93" : content.muted || content.value == 0 ? L"\xE74F" : L"\xE767";
        D2D1_RECT_F icon = D2D1::RectF(current.left + 14, top, current.left + 44, current.bottom);
        Text::Draw(context, sign, Text::Symbols(14), icon, brush.Get());
        Text::Draw(context, content.kind == Kind::Charge ? L"충전 중" : L"음량", Text::Format(12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading),
                   D2D1::RectF(icon.right, top, current.right - 54, current.bottom), brush.Get());
        std::wstring amount = content.value < 0 ? L"" : std::to_wstring(content.muted ? 0 : content.value) + L"%";
        Text::Draw(context, amount, Text::Format(13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing),
                   D2D1::RectF(current.right - 54, top, current.right - 14, current.bottom), brush.Get());
        return;
    }
    if (content.kind == Kind::Media) {
        DrawCover(context, Cover(context), tile, 9, alpha);
        D2D1_RECT_F words = D2D1::RectF(tile.right + 7, top, current.right - 10, current.bottom);
        Arriving(context, words, .22, [&] { Text::Draw(context, media.title, Text::Format(12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading), words, brush.Get()); });
        DrawArrival(context, tile, 9);
        return;
    }
    auto tileShape = Squircle(tile, 9);
    // Only charging has a tile (C# chargeTile); volume is the bare glyph.
    brush->SetColor(Color(0x2FB566, alpha));
    if (tileShape && content.kind == Kind::Charge) context->FillGeometry(tileShape.Get(), brush.Get());
    const wchar_t* glyph = content.kind == Kind::Charge ? L"" : content.muted || content.value == 0 ? L"" : L"";
    brush->SetColor(Color(0xFFFFFF, alpha));
    Text::Draw(context, glyph, Text::Symbols(11), tile, brush.Get());
    brush->SetColor(Color(0xFFFFFF, alpha));
    std::wstring label = content.kind == Kind::Charge ? L"충전 중" : L"음량";
    D2D1_RECT_F words = D2D1::RectF(tile.right + 8, top, current.right - 50, current.bottom);
    Arriving(context, words, .22, [&] { Text::Draw(context, label, Text::Format(12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading), words, brush.Get()); });
    std::wstring value = content.value < 0 ? L"" : std::to_wstring(content.muted ? 0 : content.value) + L"%";
    Text::Draw(context, value, Text::Format(12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing),
               D2D1::RectF(current.right - 60, top, current.right - 10, current.bottom), brush.Get());
    DrawArrival(context, tile, 9);
}

void Island::DrawNotice(ID2D1DeviceContext* context, float alpha) {
    // IslandNotificationView: a 28 row with the fold chevron, then (16 in, 12 up and down) the app's logo (36) beside
    // the app (11), the title (14 semibold) and up to two lines of text (12).
    const auto& card = current;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Color(0xFFFFFF, alpha), brush.Put());
    D2D1_POINT_2F chevron = D2D1::Point2F(card.right - 26, card.top + 14);
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Rotation(-90, chevron) * before);
    glyphs::Draw(context, "chevron", Color(0xFFFFFF, alpha), chevron, 14);
    context->SetTransform(before);
    float left = card.left + 16, middle = card.top + 28 + (card.bottom - card.top - 28) / 2;
    ID2D1Bitmap* logo = nullptr;
    Com<ID2D1Bitmap> made;
    if (notice.logo) {
        context->CreateBitmapFromWicBitmap(notice.logo.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(made.Put()));
        logo = made.Get();
    } else if (!notice.appId.empty()) {
        logo = Icons::Get(context, L"shell:AppsFolder\\" + notice.appId, int(36 * surface.Scale() + .5f));
    }
    if (logo) context->DrawBitmap(logo, D2D1::RectF(left, middle - 16, left + 36, middle + 20), alpha, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    float x = left + 48, right = card.right - 16, top = middle - 38;
    Arriving(context, D2D1::RectF(x, top, right, top + 78), .24, [&] {
    brush->SetColor(Color(0xFFFFFF, alpha * .8f));
    Text::Draw(context, notice.app, Text::Format(11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading), D2D1::RectF(x, top, right, top + 16), brush.Get());
    brush->SetColor(Color(0xFFFFFF, alpha));
    Text::Draw(context, notice.title, Text::Format(14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading), D2D1::RectF(x, top + 19, right, top + 39), brush.Get());
    draw::Label(context, notice.body, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, top + 42, right, top + 78), Color(0xFFFFFF, alpha * .9f), true, true);
    });
    DrawArrival(context, D2D1::RectF(left, middle - 16, left + 36, middle + 20), 10);
}

void Island::DrawCard(ID2D1DeviceContext* context, float alpha) {
    const auto& card = current;
    DrawCover(context, Cover(context), D2D1::RectF(card.left + 20, card.top + 22, card.left + 84, card.top + 86), 16, alpha);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Color(0xFFFFFF, alpha), brush.Put());
    Arriving(context, D2D1::RectF(card.left + 98, card.top + 28, card.right - 20, card.top + 76), .22, [&] {
    Text::Draw(context, media.title, Text::Format(16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading),
               D2D1::RectF(card.left + 98, card.top + 28, card.right - 20, card.top + 54), brush.Get());
    brush->SetColor(Color(0xFFFFFF, alpha * .68f));
    Text::Draw(context, media.artist, Text::Format(13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading),
               D2D1::RectF(card.left + 98, card.top + 54, card.right - 20, card.top + 76), brush.Get());
    });
    // Previous, play/pause on a light disc, next.
    auto play = PlayBox(card), previous = PreviousBox(card), next = NextBox(card);
    if (style::Fluid()) {
        // The side keys draw out from the play key.
        float parted = float(SpringPosition(std::clamp((contentAge - .24) / .5, 0.0, 1.0), .72));
        float back = (play.left - previous.left) * (1 - parted);
        previous.left += back;
        previous.right += back;
        next.left -= back;
        next.right -= back;
    }
    brush->SetColor(Color(0xFFFFFF, alpha * .16f));
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F((play.left + play.right) / 2, (play.top + play.bottom) / 2), 26, 26), brush.Get());
    brush->SetColor(Color(0xFFFFFF, alpha));
    Text::Draw(context, L"", Text::Symbols(20), previous, brush.Get());
    Text::Draw(context, media.playing ? L"" : L"", Text::Symbols(22), play, brush.Get());
    Text::Draw(context, L"", Text::Symbols(20), next, brush.Get());
    DrawArrival(context, D2D1::RectF(card.left + 20, card.top + 22, card.left + 84, card.top + 86), 16);
}

}  // namespace otb
