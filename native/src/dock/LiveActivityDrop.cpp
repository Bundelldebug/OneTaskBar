#include "dock/LiveActivityDrop.h"
#include "gfx/Colours.h"

#include <algorithm>
#include "dock/TopBar.h"
#include "core/RustFeatures.h"
#include "gfx/FrameTimer.h"
#include "ui/Draw.h"
#include "ui/LiveActivityView.h"

namespace otb {
namespace { constexpr int kAction = 100, kClock = 200; }
LiveActivityDrop::LiveActivityDrop() : LauncherPanel(L"One TaskBar · live activity", 24, Style::Rise) {
    activity::Watch(Handle());
}
LiveActivityDrop::~LiveActivityDrop() {
    Leaving();
    activity::Unwatch(Handle());
}
bool LiveActivityDrop::TunedPlate(ID2D1DeviceContext* dc,const D2D1_RECT_F& box,float)const{
    if(companionPixels<=0)return false;
    Com<ID2D1SolidColorBrush> brush;dc->CreateSolidColorBrush(D2D1::ColorF(colour::kActivityCard),brush.Put());
    if(!brush)return false;
    dc->FillRoundedRectangle(D2D1::RoundedRect(box,16,16),brush.Get());return true;
}
void LiveActivityDrop::Show(const activity::Item& value, float center, LiveActivityDrop* previous) {
    item = value;
    anchor = center;
    FromTop(3);
    if (previous) {
        previous->Leaving();
        OpenReplacing(*previous);
    } else {
        if(companionPixels<=0)HideNow();
        Open();
    }
    CompanionResumed();
}
// When the card's second changes, and never later than the usual look: its activity may be gone.
UINT LiveActivityDrop::NextLook() const {
    const UINT next = activity::NextLook(&item, 1);
    return next ? std::min(next, activity::kUsualLook) : activity::kUsualLook;
}
void LiveActivityDrop::CompanionResumed() {
    SetTimer(Handle(), kLook, NextLook(), nullptr);
    if (live_view::LoadingBar(item)) frame_timer::Start(Handle(), kBar);
    else frame_timer::Stop(Handle(), kBar);
}
D2D1_SIZE_F LiveActivityDrop::Preferred() {
    if (live_view::BudsHasImage(item)) return D2D1::SizeF(380, 212);
    if (live_view::HasCardImage(item)) return D2D1::SizeF(380, 156);
    return D2D1::SizeF(380, activity::Live(item.kind) ? 144 : item.notice ? 144 : 124);
}
D2D1_POINT_2F LiveActivityDrop::Position(float w, float, float screenWidth, float, const D2D1_RECT_F&) {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(PlacementMonitor(), &info);
    return D2D1::Point2F(std::clamp((anchor - info.rcMonitor.left) / surface.Scale() - w / 2, 8.f, std::max(8.f, screenWidth - w - 8)), companionPixels>0?8.f:TopBar::PanelTop());
}
void LiveActivityDrop::Content(ID2D1DeviceContext* context) {
    const auto box = D2D1::RectF(0, 0, width, height);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(companionPixels>0?D2D1::ColorF(colour::kActivityCard):live_view::Background(item), brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, 24, 24), brush.Get());
    if (item.notice) {
        live_view::ExternalCard(context, item, box, 1, [this](const auto& rect, bool open) { Spot(open ? 1 : 2, rect); });
    } else if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) {
        live_view::ClockCard(context, item, box, 1, [this](const auto& rect, activity::Control action) { Spot(kClock + int(action), rect); });
    } else if (activity::Live(item.kind)) {
        live_view::SourceCard(context, item, box, [this](const auto& rect, live_view::Action action) { Spot(kAction + int(action), rect); });
    } else {
        live_view::Icon(context, item, D2D1::RectF(16, 18, 48, 50));
        draw::Label(context, live_view::Title(item) + L" · " + activity::Text(item), 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                    D2D1::RectF(58, 14, width - 15, 62), live_view::Ink(item), false);
        draw::Label(context, L"녹화 중지", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(16, 76, width - 16, 114), live_view::Ink(item), false);
        Spot(3, D2D1::RectF(16, 76, width - 16, 114));
    }
}
void LiveActivityDrop::Pressed(int id) {
    const auto selected = item;
    if (id == 1 || id == 2) {
        Close();
        if (id == 1) activity::OpenItem(selected);
        else activity::DismissItem(selected);
    } else if (id == 3) {
        Close();
        activity::StopRecording();
    } else if (id >= kClock) activity::ControlItem(selected, activity::Control(id - kClock));
    else if (id >= kAction) {
        const auto action = live_view::Action(id - kAction);
        if (action == live_view::Action::Open || action == live_view::Action::Close || action == live_view::Action::Leave) Close();
        live_view::Invoke(selected, action);
    }
    if (Visible()) Refresh();
}
void LiveActivityDrop::Refresh() {
    const auto key = activity::Key(item);
    for (const auto& current : activity::List()) {
        if (activity::Key(current) != key) continue;
        const bool changed = live_view::LoadingBar(item) != live_view::LoadingBar(current);
        item = current;
        if (changed) CompanionResumed();
        else SetTimer(Handle(), kLook, NextLook(), nullptr);
        Render();
        return;
    }
    Close();
}
bool LiveActivityDrop::Extra(UINT message, WPARAM w, LPARAM, LRESULT&) {
    if (message == WM_TIMER && w == kBar) {
        if (!Visible()) frame_timer::Stop(Handle(), kBar);
        else if (otb_display_on()) Render();
        return true;
    }
    if (message != activity::kChangedMessage && !(message == WM_TIMER && w == kLook)) return false;
    if (Visible()) Refresh();
    return true;
}
void LiveActivityDrop::Leaving() {
    KillTimer(Handle(), kLook);
    frame_timer::Stop(Handle(), kBar);
}
}  // namespace otb
