#include "launcher/ActivityChips.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/LiveActivityView.h"
#include "ui/GlassMenu.h"
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {

namespace {

constexpr float kHigh = 44, kWide = 104, kRound = 44, kSpace = 8, kMargin = 12;
constexpr float kMediaFull = 132, kMediaSmall = 84;
constexpr float kCardWidth = 304, kCardHeight = 68;
constexpr UINT_PTR kClock = 1, kHold = 2;
constexpr UINT kOutside = WM_APP + 99;
// Spots: chips are 100 + index; the card's keys are below.
ActivityChips* hooked = nullptr;

D2D1_COLOR_F Rgb(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Symbol(ID2D1DeviceContext* context, const wchar_t* sign, float size, const D2D1_RECT_F& box, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) Text::Draw(context, sign, Text::Symbols(size), box, brush.Get());
}

}  // namespace

ActivityChips::Plan ActivityChips::Arrange(float gap, bool media, int waiting) {
    // Three in all while they fit (full, else round), otherwise two (full, else round); two even when the room is
    // short of that.
    int count = std::min(waiting, media ? 2 : 3);
    auto room = [&](int chips, bool round) {
        float wide = round ? kRound : kWide;
        float own = chips * wide + std::max(0, chips - 1) * kSpace;
        return media ? own + (chips ? kSpace : 0) + (round ? kMediaSmall : kMediaFull) : own;
    };
    Plan plan;
    for (int chips = count; chips >= 0; --chips) {
        bool two = chips + (media ? 1 : 0) <= 2;
        for (bool round : {false, true})
            if (room(chips, round) <= gap || (two && round)) {
                plan.chips = chips;
                plan.round = round;
                plan.mediaRoom = gap - chips * ((round ? kRound : kWide) + kSpace);
                return plan;
            }
    }
    plan.mediaRoom = gap;
    return plan;
}

bool ActivityChips::SelfTest(std::string& report) {
    bool all = true;
    auto check = [&](bool ok, const char* name) {
        all = all && ok;
        report += std::string(name) + (ok ? " ok; " : " FAIL; ");
    };
    Plan plan = Arrange(900, true, 3);
    check(plan.chips == 2 && !plan.round, "threeWithMedia");
    plan = Arrange(900, false, 3);
    check(plan.chips == 3 && !plan.round, "threeWithout");
    plan = Arrange(300, true, 2);
    check(plan.chips == 2 && plan.round, "threeRoundWhenTight");
    plan = Arrange(180, true, 2);
    check(plan.chips == 1 && plan.round, "twoWhenTighter");
    plan = Arrange(120, false, 3);
    check(plan.chips == 2 && plan.round, "twoWithoutMedia");
    plan = Arrange(40, true, 2);
    check(plan.chips == 1, "neverFewerThanTwo");
    plan = Arrange(900, true, 0);
    check(plan.chips == 0 && plan.mediaRoom == 900, "mediaAlone");
    return all;
}

ActivityChips::ActivityChips(std::function<Place()> where, std::function<HMONITOR()> screen) : place(std::move(where)), monitor(std::move(screen)) {
    surface.reset(new Surface(L"One TaskBar · live activities", false, false));
    surface->OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
    activity::Watch(surface->Handle());
    Refresh();
}

ActivityChips::~ActivityChips() {
    CancelHold();
    FrameClock::Instance().Stop(this);
    activity::Unwatch(surface->Handle());
    if (outside) UnhookWindowsHookEx(outside);
    if (hooked == this) hooked = nullptr;
}

HWND ActivityChips::Handle() const { return surface->Handle(); }

float ActivityChips::Reserved(float gap, bool media) const {
    int waiting = int(activity::List().size());
    Plan plan = Arrange(gap, media, waiting);
    const float length = plan.chips * ((plan.round ? kRound : kWide) + kSpace);
    return length - (!media && plan.chips ? kSpace : 0.f);
}

float ActivityChips::SideLength(bool media) const {
    return style::DockVertical() ? float(Arrange(1000, media, int(activity::List().size())).chips) * (kHigh + kSpace) : 0.f;
}

void ActivityChips::ReadItems() {
    items = activity::List();
    if (!preferredKey.empty()) {
        const auto found = std::find_if(items.begin(), items.end(), [&](const auto& item) { return activity::Key(item) == preferredKey; });
        if (found != items.end()) std::rotate(items.begin(), found, found + 1);
        else preferredKey.clear();
    }
}

void ActivityChips::Refresh() {
    surface->SetZoom(style::DockZoom());
    surface->UseMonitorDpi(monitor ? monitor() : style::DockMonitor());
    ReadItems();
    Layout();
    bool wanted = !chips.empty();
    if (open >= 0) {
        // The card follows its activity; it folds when that one is gone.
        open = -1;
        for (size_t i = 0; i < chips.size(); ++i)
            if (activity::Key(items[i]) == openKey) open = int(i);
        if (open < 0) Fold();
    }
    if (!wanted) {
        if (shown) {
            Fold();
            FrameClock::Instance().Stop(this);
            surface->Hide();
            shown = false;
        }
        KillTimer(surface->Handle(), kClock);
        return;
    }
    bool running = false;
    for (size_t i = 0; i < chips.size(); ++i) running = running || items[i].running;
    if (running) SetTimer(surface->Handle(), kClock, open >= 0 && openKind == activity::Kind::Stopwatch ? 100 : 500, nullptr);
    else KillTimer(surface->Handle(), kClock);
    PlaceWindow();
    Paint();
    if (!shown) {
        shown = true;
        surface->Show();
    }
}

void ActivityChips::Layout() {
    chips.clear();
    Place at = place();
    if (!at.shown || items.empty()) return;
    Plan plan = Arrange(at.gap, at.media, int(items.size()));
    round = plan.round;
    bool side = style::DockVertical();
    float x = at.media ? at.mediaRight + kSpace : kMargin;
    float y = at.top;
    if (side) {
        x = at.mediaRight;  // the side capsule's own column
        y = at.media ? at.mediaBottom + kSpace : kMargin;
        round = true;
    }
    float wide = round ? kRound : kWide;
    if (style::DockBottomLeft() && !at.media) {
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
        const float width = (info.rcMonitor.right - info.rcMonitor.left) / surface->Scale();
        x = (width - (plan.chips * wide + std::max(0, plan.chips - 1) * kSpace)) / 2;
    }
    for (int i = 0; i < plan.chips && i < int(items.size()); ++i) {
        chips.push_back(Box{x, y, wide, kHigh});
        if (side) y += kHigh + kSpace;
        else x += wide + kSpace;
    }
}

ActivityChips::Box ActivityChips::CardBox() const {
    const Box& chip = chips[open];
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
    float s = surface->Scale();
    float width = (info.rcMonitor.right - info.rcMonitor.left) / s;
    const bool clock = items[open].kind == activity::Kind::Timer || items[open].kind == activity::Kind::Stopwatch;
    const float wide = clock ? 357.f : kCardWidth;
    const float height = clock ? 108.f : items[open].kind == activity::Kind::Recording ? kCardHeight : 124.f;
    if (style::DockVertical()) {
        float x = style::dockEdge == 0 ? chip.x + chip.w + kSpace : chip.x - kSpace - wide;
        return Box{x, chip.y, wide, height};
    }
    float x = std::clamp(chip.x, kMargin, std::max(kMargin, width - kMargin - wide));
    float y = style::DockAtTop() ? chip.y + chip.h + kSpace : chip.y - kSpace - height;
    return Box{x, y, wide, height};
}

void ActivityChips::PlaceWindow() {
    if (chips.empty()) return;
    float left = chips[0].x, top = chips[0].y, right = left, bottom = top;
    auto add = [&](const Box& box) {
        left = std::min(left, box.x);
        top = std::min(top, box.y);
        right = std::max(right, box.x + box.w);
        bottom = std::max(bottom, box.y + box.h);
    };
    for (const auto& chip : chips) add(chip);
    if (open >= 0) card = CardBox();
    if (open >= 0 || grow > 0) add(card);
    float s = surface->Scale();
    Box next{std::floor(left * s) / s, std::floor(top * s) / s, 0, 0};
    next.w = std::ceil(right * s) / s - next.x;
    next.h = std::ceil(bottom * s) / s - next.y;
    if (next.x != host.x || next.y != host.y || next.w != host.w || next.h != host.h) {
        host = next;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
        surface->Place(info.rcMonitor.left + int(host.x * s + .5f), info.rcMonitor.top + int(host.y * s + .5f), int(host.w * s + .5f), int(host.h * s + .5f));
    }
}

void ActivityChips::Paint() {
    if (chips.empty()) return;
    spots.clear();
    auto local = [this](const Box& box) { return D2D1::RectF(box.x - host.x, box.y - host.y, box.x - host.x + box.w, box.y - host.y + box.h); };
    const D2D1_COLOR_F light = Rgb(0xFFFFFF);
    // The window takes the pointer only on its pieces.
    D2D1_RECT_F input = local(chips[0]);
    auto join = [&input](const D2D1_RECT_F& box) {
        input.left = std::min(input.left, box.left);
        input.top = std::min(input.top, box.top);
        input.right = std::max(input.right, box.right);
        input.bottom = std::max(input.bottom, box.bottom);
    };
    surface->Draw([&](ID2D1DeviceContext* context) {
        for (size_t i = 0; i < chips.size(); ++i) {
            if (int(i) == open) continue;
            const auto& item = items[i];
            D2D1_RECT_F box = local(chips[i]);
            join(box);
            Fill(context, box, kHigh / 2, live_view::Background(item));
            if (flightLight > 0 && (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch)) {
                Com<ID2D1SolidColorBrush> rim;
                context->CreateSolidColorBrush(Rgb(0xA8A2FF, flightLight * .8f), rim.Put());
                const auto edge = D2D1::RectF(box.left + 1, box.top + 1, box.right - 1, box.bottom - 1);
                if (rim) context->DrawRoundedRectangle(D2D1::RoundedRect(edge, 21, 21), rim.Get(), 1.5f);
            }
            D2D1_RECT_F disc = D2D1::RectF(box.left + 8, box.top + 8, box.left + 36, box.top + 36);
            if (!item.notice) Fill(context, disc, item.kind == activity::Kind::Recording ? 14.f : 9.f, Rgb(activity::Colour(item.kind)));
            live_view::Icon(context, item, disc);
            if (!round)
                draw::Label(context, activity::Text(item), 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                            D2D1::RectF(disc.right + 2, box.top, box.right - 8, box.bottom), item.notice ? live_view::Ink(item) : item.running ? light : Rgb(0xFFFFFF, .55f), false);
            spots.push_back(Spot{box, kChip + int(i)});
        }
        if (items.size() > chips.size() && !chips.empty()) {
            const auto last = local(chips.back());
            const auto more = D2D1::RectF(last.right - 18, last.bottom - 18, last.right, last.bottom);
            Fill(context, more, 9, Rgb(0x000000, .8f));
            draw::Label(context, L"+", 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, more, light, false);
            spots.push_back({more, kMore});
        }
        if (open < 0 && grow <= 0) return;
        const auto& item = items[open >= 0 ? open : 0];
        Box from = open >= 0 ? chips[open] : chips[0];
        float k = float(grow);
        Box now{from.x + (card.x - from.x) * k, from.y + (card.y - from.y) * k, from.w + (card.w - from.w) * k, from.h + (card.h - from.h) * k};
        D2D1_RECT_F box = local(now);
        join(box);
        Fill(context, box, std::min(22.f, std::min(box.bottom - box.top, box.right - box.left) / 2), live_view::Background(item));
        if (open < 0) return;
        float alpha = std::clamp((k - .55f) / .45f, 0.f, 1.f);
        spots.push_back(Spot{box, kCard});
        if (alpha <= 0) return;
        if (item.notice) {
            live_view::ExternalCard(context, item, box, alpha, [&](const auto& target, bool openApp) {
                spots.push_back({target, openApp ? kOpen : kClose});
            });
            return;
        }
        if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) {
            live_view::ClockCard(context, item, box, alpha, [&](const auto& target, activity::Control action) {
                spots.push_back({target, action == activity::Control::Toggle ? kToggle : action == activity::Control::Reset ? kReset : kLap});
            });
            return;
        }
        float middle = (box.top + box.bottom) / 2, x = box.left + 12;
        auto key = [&](int id, const wchar_t* sign, D2D1_COLOR_F face, D2D1_COLOR_F ink) {
            D2D1_RECT_F disc = D2D1::RectF(x, middle - 22, x + 44, middle + 22);
            face.a *= alpha * (pressed == id ? .65f : 1);
            ink.a *= alpha;
            Fill(context, disc, 22, face);
            Symbol(context, sign, 16, disc, ink);
            spots.push_back(Spot{disc, id});
            x += 50;
        };
        D2D1_COLOR_F orange = Rgb(0xFF9F0A);
        if (item.kind == activity::Kind::Recording) {
            key(kStop, L"\xE71A", Rgb(0xC4121F), light);
            draw::Label(context, loc::T(L"화면 녹화"), 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x + 2, box.top, x + 100, box.bottom),
                        Rgb(0xFFFFFF, alpha), false);
        } else {
            key(kOpen, L"\xE8A7", Rgb(0xFF9F0A, .28f), orange);
            key(kClose, L"\xE711", Rgb(0xFFFFFF, .16f), light);
        }
        D2D1_COLOR_F ink = item.kind == activity::Kind::Recording ? Rgb(0xFF453A, alpha) : Rgb(0xFF9F0A, alpha);
        draw::Label(context, activity::Text(item, item.kind == activity::Kind::Stopwatch), 26, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing,
                    D2D1::RectF(x - 4, box.top, box.right - 18, box.bottom), ink, false);
    });
    surface->SetInputArea(input);
}

void ActivityChips::Open(int index) {
    if (index < 0 || index >= int(chips.size())) return;
    if (expanding) expanding();
    open = index;
    openKind = items[index].kind;
    openKey = activity::Key(items[index]);
    card = CardBox();
    grow = 0;
    growFrom = 0;
    growTo = 1;
    growTime = 0;
    hooked = this;
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &ActivityChips::OutsideHook, GetModuleHandleW(nullptr), 0);
    Refresh();
    Animate();
}

void ActivityChips::Fold() {
    CancelHold();
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
    if (open < 0) return;
    open = -1;
    grow = 0;
    growTo = 0;
    FrameClock::Instance().Stop(this);
    if (shown && !chips.empty()) {
        PlaceWindow();
        Paint();
    }
}

void ActivityChips::Animate() {
    if (!style::Animations()) {
        grow = growTo;
        PlaceWindow();
        Paint();
        return;
    }
    FrameClock::Instance().Run(this, [this](double seconds) {
        // The Now Bar's critically damped spring.
        growTime += seconds;
        double k = 1 - (1 + 30 * growTime) * std::exp(-30 * growTime);
        bool settled = k > .998;
        grow = growFrom + (growTo - growFrom) * (settled ? 1 : k);
        Paint();
        return !settled;
    });
}

void ActivityChips::Tick() {
    // The times move with the clock; the list changes by message.
    ReadItems();
    if (items.size() < chips.size() || (open >= 0 && (open >= int(items.size()) || activity::Key(items[open]) != openKey))) {
        Refresh();
        return;
    }
    if (shown && !FrameClock::Instance().Running(this)) Paint();
}

void ActivityChips::CancelHold() {
    KillTimer(surface->Handle(), kHold);
    heldIndex = -1;
    if (GetCapture() == surface->Handle()) ReleaseCapture();
}

void ActivityChips::FlightBump(double progress) {
    flightLight = progress < 0 ? 0.f : float(std::sin(std::clamp(progress, 0.0, 1.0) * 3.141592653589793));
    if (shown) Paint();
}

bool ActivityChips::FlightTarget(HMONITOR on, RECT& rect) const {
    if (!shown || on != (monitor ? monitor() : style::DockMonitor())) return false;
    for (size_t i = 0; i < chips.size(); ++i) {
        if (items[i].kind != activity::Kind::Timer && items[i].kind != activity::Kind::Stopwatch) continue;
        const Box& box = int(i) == open ? card : chips[i];
        POINT at{};
        ClientToScreen(surface->Handle(), &at);
        const float s = surface->Scale();
        rect = RECT{at.x + LONG((box.x - host.x) * s), at.y + LONG((box.y - host.y) * s),
                    at.x + LONG((box.x - host.x + box.w) * s), at.y + LONG((box.y - host.y + box.h) * s)};
        return IsWindowVisible(surface->Handle());
    }
    return false;
}

bool ActivityChips::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float s = surface->Scale(), x = GET_X_LPARAM(l) / s, y = GET_Y_LPARAM(l) / s;
    auto hit = [&]() {
        for (auto it = spots.rbegin(); it != spots.rend(); ++it)
            if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
        return 0;
    };
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    case WM_LBUTTONDOWN:
        style::UsePanelMonitor(monitor ? monitor() : style::DockMonitor());
        pressed = hit();
        longPressed = false;
        heldAt = POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        heldIndex = pressed >= kChip ? pressed - kChip : pressed == kCard ? open : -1;
        if (heldIndex >= 0) {
            SetCapture(surface->Handle());
            SetTimer(surface->Handle(), kHold, 550, nullptr);
        }
        if (shown) Paint();
        return true;
    case WM_LBUTTONUP: {
        int id = hit(), was = longPressed ? 0 : pressed;
        CancelHold();
        pressed = 0;
        if (id && id == was) {
            if (id >= kChip) Open(id - kChip);
            else if (id == kMore) ShowList();
            else if (open >= 0 && (id == kToggle || id == kReset || id == kLap)) {
                const auto item = items[open];
                const auto action = id == kToggle ? activity::Control::Toggle : id == kReset ? activity::Control::Reset : activity::Control::Lap;
                if (probeControl) probeControl(item, action);
                else activity::ControlItem(item, action);
            } else if (open >= 0 && id == kOpen) {
                const auto item = items[open];
                Fold();
                if (probeOpen) probeOpen(item);
                else activity::OpenItem(item);
            } else if (open >= 0 && id == kClose) {
                const auto item = items[open];
                Fold();
                activity::DismissItem(item);
            } else if (open >= 0 && id == kStop) {
                Fold();
                activity::StopRecording();
            } else if (id == kCard) {
                Fold();
            }
        }
        if (shown) Paint();
        return true;
    }
    case WM_MOUSEMOVE:
        if (heldIndex >= 0 && (std::abs(GET_X_LPARAM(l) - heldAt.x) > 8 * s || std::abs(GET_Y_LPARAM(l) - heldAt.y) > 8 * s)) CancelHold();
        return false;
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        CancelHold();
        pressed = 0;
        return false;
    case WM_RBUTTONUP: {
        Fold();
        ShowList();
        return true;
    }
    case WM_TIMER:
        if (w == kHold && heldIndex >= 0 && heldIndex < int(items.size())) {
            const auto item = items[heldIndex];
            longPressed = true;
            CancelHold();
            Fold();
            if (probeOpen) probeOpen(item);
            else activity::OpenItem(item);
        }
        if (w == kClock) Tick();
        return true;
    case activity::kChangedMessage:
        if (changed) changed();
        else Refresh();
        return true;
    case kOutside:
        Fold();
        return true;
    case WM_DISPLAYCHANGE:
        host = Box{};
        Refresh();
        return false;
    default:
        return false;
    }
}

LRESULT CALLBACK ActivityChips::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && !hooked->fixedProbe && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        // The window's input region is the card and the chips.
        if (WindowFromPoint(data->pt) != hooked->surface->Handle()) PostMessageW(hooked->surface->Handle(), kOutside, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
