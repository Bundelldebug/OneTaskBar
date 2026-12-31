#include "dock/Dock.h"
#include "gfx/Colours.h"
#include "system/WindowsUpdate.h"
#include "ui/Loc.h"
#include "dock/DuoStatus.h"
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

namespace {

constexpr float kThick = style::kDockThickness, kMiddle = kThick / 2, kMargin = style::kSideDockMargin;
constexpr float kSideExtraStep = 26, kSideTextInset = 2, kSideTextWidth = 38;
// The clock from top to bottom: the room above it, its lines, the room below it, the count of notifications.
constexpr float kClockAbove = 3, kClockHalfDay = 14, kClockTime = 16, kClockDate = 15, kClockBelow = 9, kClockLeast = 28;
constexpr float kSideBadge = 15, kSideBadgeGap = 4, kSideBadgeBelow = 3;
constexpr float kStartKey = 40;

// How tall the clock is with the lines it shows.
float SideClockHeight(int mode, bool halfDay, bool badge) {
    const float lines = (mode != 2 ? (halfDay ? kClockHalfDay : 0) + kClockTime : 0) + (mode != 1 ? kClockDate : 0);
    return std::max(kClockLeast, kClockAbove + lines + kClockBelow) + (badge ? kSideBadgeGap + kSideBadge + kSideBadgeBelow : 0);
}

bool SideHasAmPm() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t ampm[20] = L"";
    return GetTimeFormatEx(loc::Locale(), 0, &now, L"tt", ampm, ARRAYSIZE(ampm)) > 1 && ampm[0] != 0;
}

float FitSideText(const std::wstring& text, float preferred, float minimum, DWRITE_FONT_WEIGHT weight) {
    float size = preferred;
    while (size > minimum + .01f && draw::TextWidth(text, size, weight) > kSideTextWidth)
        size -= .5f;
    return std::max(minimum, size);
}

}  // namespace

int Dock::Along(LPARAM point) const {
    return style::DockVertical() ? GET_Y_LPARAM(point) : GET_X_LPARAM(point);
}
D2D1_POINT_2F Dock::AppPoint(float along, float across) const {
    return style::DockVertical() ? D2D1::Point2F(kThick - across, along) : D2D1::Point2F(along, across);
}
D2D1_RECT_F Dock::AppRect(const D2D1_RECT_F& r) const {
    return style::DockVertical() ? D2D1::RectF(kThick - r.bottom, r.left, kThick - r.top, r.right) : r;
}
RECT Dock::AppColumn(float along, float length) const {
    RECT box{};
    GetWindowRect(apps.Handle(), &box);
    float scale = apps.Scale();
    if (style::DockVertical()) {
        box.top += LONG(along * scale);
        box.bottom = box.top + LONG(length * scale);
    } else {
        box.left += LONG(along * scale);
        box.right = box.left + LONG(length * scale);
    }
    return box;
}

void Dock::PlaceSideDock(const MONITORINFO& info, float& scale, float& length) {
    float statusAt = length - statusWidth - kMargin;
    const float statusLimit = displayStatus ? statusAt : length;
    SplitOverflow(statusLimit);
    appsWidth = appFirst + pitch * float(items.size() + (hidden.empty() ? 0 : 1)) + 22;
    float at = std::max(MinimumApps(statusLimit), std::min((length - appsWidth) / 2, statusLimit - appsWidth - kMargin));
    bool left = style::dockEdge == 0;
    int cross = int(kThick * scale + .5f);
    int x = left ? info.rcMonitor.left + int(kMargin * scale) : info.rcMonitor.right - int(kMargin * scale) - cross;
    if (!replace) {
        x = left ? std::max<LONG>(x, info.rcWork.left + int(kMargin * scale)) : std::min<LONG>(x, info.rcWork.right - int(kMargin * scale) - cross);
    }
    sideLeft = x;
    pillTop = info.rcMonitor.top + int(at * scale + .5f);
    startTop = info.rcMonitor.top + int((at - 52) * scale + .5f);
    sideStatusTop = info.rcMonitor.top + int(statusAt * scale + .5f);
    style::dockLift = 0;
    if (replace) {
        UINT side = left ? ABE_LEFT : ABE_RIGHT;
        if (appbar && (reservedSide != side || reservedMonitor != Monitor()))
            Reserve(0);
        reservedSide = side;
        reservedMonitor = Monitor();
        int band = behindDock || autoHide ? 0 : int((kThick + 2 * spacing) * scale + .5f);
        if (NeedsReservation(band, info.rcMonitor))
            Reserve(band);
    }
    if (edge) {
        int strip = std::max(2, int(2 * scale / style::DockZoom()));
        SetWindowPos(edge, HWND_TOPMOST, left ? info.rcMonitor.left : info.rcMonitor.right - strip, info.rcMonitor.top,
                     strip, info.rcMonitor.bottom - info.rcMonitor.top,
                     SWP_NOACTIVATE | (away && !concealedFull && !concealedTray ? SWP_SHOWWINDOW : 0));
    }
    const RECT row{x, pillTop, x + cross, pillTop + int(appsWidth * scale + .5f)};
    const RECT button{x + int(2 * scale), startTop, x + int(2 * scale) + int(kStartKey * scale + .5f), startTop + int(kStartKey * scale + .5f)};
    MoveRow(row, button, true);
    status.Place(x, sideStatusTop, cross, int(statusWidth * scale + .5f));
}

void Dock::LayoutSide(const MONITORINFO& info) {
    float scale = apps.Scale();
    float length = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
    bool connected = false;
    bool battery = ReadBattery(connected) >= 0;
    powerWidth = !duoStatus && (battery || desktopWatts > 0) ? 22.f : 0.f;
    updateWidth = winupdate::RestartPending() ? 26.f : 0.f;
    const float quickHeight = duoStatus ? 38.f : (network.present ? 52.f : 30.f);
    clockWidth = SideClockHeight(clockMode, clockMode != 2 && SideHasAmPm(), noticeBadge && noticeCount > 0);
    float baseStatus = 24.f + updateWidth + quickHeight + powerWidth + float(extras.size()) * kSideExtraStep + clockWidth + 2.f;
    float pinned = pinnedTray.Layout(24, std::max(24.f, std::min(240.f, length - baseStatus - 250)), true);
    updateX = 24.f + pinned;
    quickX = updateX + updateWidth;
    powerX = quickX + quickHeight;
    extrasX = powerX + powerWidth;
    clockX = extrasX + float(extras.size()) * kSideExtraStep;
    statusWidth = clockX + clockWidth + 2.f;
    PlaceSideDock(info, scale, length);
    start.SetGlassShape(D2D1::RectF(0, 0, kStartKey, kStartKey), kStartKey / 2);
    status.SetGlassShape(D2D1::RectF(0, 0, kThick, statusWidth), kMiddle);
    start.SetInputArea(D2D1::RectF(0, 0, kStartKey, kStartKey));
    status.SetInputArea(D2D1::RectF(0, 0, kThick, statusWidth));
    DrawStart();
    DrawStatus();
    if (presence < 1)
        ApplyPresence();
}

int Dock::SideStatusHit(float dip) const {
    if (dip < 2 || dip >= statusWidth - 2)
        return -1;
    if (dip < 24)
        return kTray;
    if (updateWidth > 0 && dip >= updateX && dip < quickX)
        return kUpdate;
    if (dip < quickX)
        return -1;
    if (dip < powerX)
        return kQuick;
    if (dip < extrasX)
        return kPower;
    if (dip < clockX)
        return kExtra + int((dip - extrasX) / kSideExtraStep);
    return kClock;
}

void Dock::DrawSideClock(ID2D1DeviceContext*& context, auto& ink, auto& part) {
    part(kClock, clockX + clockWidth / 2, [&] {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        float y = clockX + kClockAbove;
        if (clockMode != 2) {
            wchar_t ampm[20] = L"", hms[24] = L"";
            GetTimeFormatEx(loc::Locale(), 0, &now, L"tt", ampm, ARRAYSIZE(ampm));
            GetTimeFormatEx(loc::Locale(), 0, &now, seconds ? L"h:mm:ss" : L"h:mm", hms, ARRAYSIZE(hms));
            if (ampm[0]) {
                const std::wstring text(ampm);
                const float size = FitSideText(text, 10.f, 8.f, DWRITE_FONT_WEIGHT_NORMAL);
                draw::Label(context, text, size, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                            D2D1::RectF(kSideTextInset, y, kThick - kSideTextInset, y + kClockHalfDay), ink(), false);
                y += kClockHalfDay;
            }
            const std::wstring text(hms);
            const float size = FitSideText(text, 12.f, 8.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            draw::Label(context, text, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                        D2D1::RectF(kSideTextInset, y, kThick - kSideTextInset, y + kClockTime), ink(), false);
            y += kClockTime;
        }
        if (clockMode != 1) {
            wchar_t date[24] = L"";
            GetDateFormatEx(loc::Locale(), 0, &now, L"MM-dd", date, ARRAYSIZE(date), nullptr);
            const std::wstring text(date);
            const float size = FitSideText(text, 10.5f, 8.5f, DWRITE_FONT_WEIGHT_NORMAL);
            draw::Label(context, text, size, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                        D2D1::RectF(kSideTextInset, y, kThick - kSideTextInset, y + kClockDate), ink(), false);
            y += kClockDate;
        }
        if (noticeBadge && noticeCount > 0) {
            Com<ID2D1SolidColorBrush> brush;
            context->CreateSolidColorBrush(D2D1::ColorF(colour::kBadgeRed), brush.Put());
            const std::wstring count = noticeCount > 9 ? L"9+" : std::to_wstring(noticeCount);
            const float badgeW = noticeCount > 9 ? 22.f : 16.f;
            const float top = y + kSideBadgeGap;
            const D2D1_RECT_F badge = D2D1::RectF(kMiddle - badgeW / 2, top, kMiddle + badgeW / 2, top + kSideBadge);
            if (brush)
                context->FillRoundedRectangle(D2D1::RoundedRect(badge, kSideBadge / 2, kSideBadge / 2), brush.Get());
            draw::Label(context, count, 9.5f, DWRITE_FONT_WEIGHT_BOLD, Align::Center,
                        badge, D2D1::ColorF(colour::kWhite), false);
        }
    });
}

void Dock::DrawSideWifi(ID2D1DeviceContext*& context, auto& ink, auto& part, float& quickOffset) {
    (void)quickOffset;
    part(kQuick, (quickX + powerX) / 2, [&] {
        WifiMark mark{};
        if (network.present) {
            const int signal = network.quality;
            mark.bars = signal < 0 ? 3 : signal >= 75 ? 3 : signal >= 40 ? 2 : signal > 0 ? 1 : 0;
            mark.generation = network.generation;
            mark.traffic = traffic;
        }
        if (duoStatus) {
            bool connected = false;
            DuoState state;
            state.level = ReadBattery(connected);
            state.powered = connected;
            state.low = state.level >= 0 && state.level <= 20 && !connected;
            state.ink = ink();
            state.darkDock = !darkInk[2];
            if (network.present) {
                state.network = network.connected ? "wifi" : "wifi-disconnected";
                state.mark = mark;
                state.networkAlpha = network.connected ? 1.f : .55f;
            }
            state.dots = muted || volume <= 0 ? 0 : std::min(4, (volume + 24) / 25);
            DrawDuoStatus(context, D2D1::Point2F(6, quickX + 2.f), state, duoPhase);
        } else {
            const char* sound = muted || volume <= 0 ? "mute" : volume <= 33 ? "volume-low" : "volume";
            if (network.present) {
                glyphs::Draw(context, network.connected ? "wifi" : "wifi-disconnected", ink(network.connected ? 1.f : .55f),
                             D2D1::Point2F(kMiddle, quickX + 13.f), 22, &mark);
                glyphs::Draw(context, sound, ink(), D2D1::Point2F(kMiddle, quickX + 38.f), 20);
            } else {
                glyphs::Draw(context, sound, ink(), D2D1::Point2F(kMiddle, quickX + 15.f), 20);
            }
        }
    });
}

void Dock::DrawSideBluetooth(ID2D1DeviceContext*& context, auto& ink, bool& quickTaken, bool& clockTaken, auto& part) {
    float quickOffset = pinnedTray.Length() + updateWidth;
    if (updateWidth > 0) {
        part(kUpdate, updateX + updateWidth / 2, [&] {
            glyphs::Draw(context, "windows-update", ink(), D2D1::Point2F(kMiddle, updateX + updateWidth / 2), 20);
        });
    }
    if (!quickTaken) {
        DrawSideWifi(context, ink, part, quickOffset);
    }
    if (powerWidth > 0) {
        part(kPower, powerX + 11, [&] {
        bool connected = false;
        const int battery = ReadBattery(connected);
        auto options = PowerOptions(battery, connected);
        const auto at = D2D1::RectF(kSideTextInset, powerX + 2, kThick - kSideTextInset, powerX + 20);
        const auto fitted = ChargeWithin(charge, at, at);
        DrawBatteryPill(context, at, battery, connected, charging >= 0 ? &fitted : nullptr, &options);
        });
    }
    if (!clockTaken) {
        DrawSideClock(context, ink, part);
    }
    for (size_t i = 0; i < extras.size(); ++i) {
        static const std::vector<std::pair<std::wstring, const char*>> kinds{
            {L"bluetooth", "bluetooth"}, {L"buds", "earbuds"}, {L"calendar", "calendar"}, {L"capture", "screenshot"},
            {L"manager", "task-manager"}, {L"settings", "home"}, {L"touch-keyboard", "keyboard"}, {L"cast", "cast"}, {L"desktop", "show-desktop"}};
        part(kExtra + int(i), extrasX + (i + .5f) * kSideExtraStep, [&] {
            if (IsMeter(extras[i])) {
                DrawMeter(context, extras[i], D2D1::Point2F(kMiddle, extrasX + (i + .5f) * kSideExtraStep), ink(), true);
                return;
            }
            for (const auto& kind : kinds)
                if (kind.first == extras[i])
                    glyphs::Draw(context, kind.second, ink(), D2D1::Point2F(kMiddle, extrasX + (i + .5f) * kSideExtraStep), 20);
        });
    }
}

void Dock::DrawSideStatus() {
    status.Draw([&](ID2D1DeviceContext* c) {
        auto ink = [this](float a = 1.f) {
            return darkInk[2] ? D2D1::ColorF(colour::kDarkInk, a) : D2D1::ColorF(colour::kWhite, a);
        };
        bool quickTaken = false, clockTaken = false;  // nothing gives way
        float gap = (quickTaken ? (powerX - quickX) : clockTaken ? clockWidth : 0) * takenK;
        material::DockPlate(c, D2D1::RectF(0, quickTaken ? gap : 0, kThick, statusWidth - (clockTaken ? gap : 0)), kMiddle);
        auto part = [&](int id, float y, const std::function<void()>& draw) {
            const ButtonPress& press = statusPress[id];
            if (press.AtRest()) {
                draw();
                return;
            }
            D2D1_MATRIX_3X2_F before;
            c->GetTransform(&before);
            c->SetTransform(D2D1::Matrix3x2F::Scale(press.scale.value, press.scale.value, D2D1::Point2F(kMiddle, y)) * before);
            c->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                              D2D1::IdentityMatrix(), press.opacity.value), nullptr);
            draw();
            c->PopLayer();
            c->SetTransform(before);
        };
        part(kTray, 14 + (quickTaken ? gap : 0), [&] {
            D2D1_POINT_2F center = D2D1::Point2F(kMiddle, 14 + (quickTaken ? gap : 0));
            D2D1_MATRIX_3X2_F before;
            c->GetTransform(&before);
            c->SetTransform(D2D1::Matrix3x2F::Rotation(style::dockEdge == 0 ? 90.f : -90.f, center) * before);
            glyphs::Draw(c, "up", ink(), center, 19);
            c->SetTransform(before);
        });
        pinnedTray.Draw(c, ink(), quickTaken ? gap : 0);
        DrawSideBluetooth(c, ink, quickTaken, clockTaken, part);
    });
}

float Dock::MinimumApps(float statusAt) const {
    const float base = edgeGap + 2 + kStartKey + startGap;
    if (style::DockBottomLeft() || mediaSpace <= 0) return base;
    if (style::DockVertical()) {
        const float minAppsRow = appFirst + kAppPitch * 3 + 22.f + kMargin;
        return std::min(mediaSpace, std::max(1.f, statusAt - minAppsRow)) + base + 10;
    }
    // Horizontal bottom/top dock: NowBar computes gap = startX - 24 where startX = x - startGap - kStartKey.
    // Keep at least three app slots plus overflow/padding visible on narrow displays.
    constexpr float kNowBarLeftLead = 24.f;  // 12 DIP outer margin + 12 DIP gap before start button
    constexpr float kTrailingPad = 22.f;
    const float mediaOrigin = std::max(base, kNowBarLeftLead + kStartKey + startGap);
    const float minAppsRow = appFirst + kAppPitch * 3 + kTrailingPad + 12.f;
    const float maxMedia = std::max(0.f, statusAt - minAppsRow - mediaOrigin);
    return std::max(base, mediaOrigin + std::min(mediaSpace, maxMedia));
}
void Dock::SetMediaSpace(float length) {
    if (mediaSpace == length)
        return;
    mediaSpace = length;
    Layout();
    DrawApps();
}

std::string Dock::CheckGeometry() const {
    RECT a{}, b{};
    GetWindowRect(apps.Handle(), &a);
    GetWindowRect(status.Handle(), &b);
    float scale = apps.Scale();
    bool side = style::DockVertical();
    bool sizes = std::abs((side ? a.right - a.left : a.bottom - a.top) - kThick * scale) <= 1 &&
                 std::abs((side ? b.bottom - b.top : b.right - b.left) - statusWidth * scale) <= 1;
    bool hit = items.empty() || HitItem(int((ItemX(0) + pitch / 2) * scale)) == 0;
    bool statusHit = !side || (SideStatusHit(13) == kTray && SideStatusHit(41) == kQuick && SideStatusHit(clockX + 1) == kClock);
    RECT key = AppColumn(searchButton ? 10.f : appFirst, searchButton ? 42.f : pitch);
    bool anchor = key.left >= a.left && key.right <= a.right && key.top >= a.top && key.bottom <= a.bottom;
    return sizes && hit && statusHit && anchor ? "PASS" : "FAIL";
}
}  // namespace otb
