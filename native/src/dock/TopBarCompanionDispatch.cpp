#include "dock/TopBar.h"
#include "dock/MediaDrop.h"
#include "dock/LiveActivityDrop.h"
#include "shell/DataStore.h"
#include "core/Json.h"
#include "ui/Style.h"
#include <algorithm>
#include <windowsx.h>

namespace otb {
namespace {
using Panel=TopBar::CompanionPanel;
const char* HoverKey(Panel panel) {
    switch(panel) {
    case Panel::Home:return "TopBarHoverHome";
    case Panel::Calendar:return "TopBarHoverCalendar";
    case Panel::Notifications:return "TopBarHoverNotifications";
    case Panel::Clipboard:return "TopBarHoverClipboard";
    case Panel::Output:return "TopBarHoverOutput";
    default:return nullptr;
    }
}
Panel HoverTarget(int id) {
    switch(id) {
    case -1:return Panel::Home;
    case 1:return Panel::Calendar;
    case 5:return Panel::Notifications;
    case 7:return Panel::Output;
    case TopBar::kCompanionClipboard:return Panel::Clipboard;
    default:return Panel::Widget;
    }
}
}
bool TopBar::HoverEnabled(CompanionPanel target) const {
    const auto* key=HoverKey(target);
    if(!key || !style::companionBar || concealed || probe)return false;
    return Json::ReadFile(LegacyDataFolder()+L"\\settings.json")[key].Bool(false);
}
void TopBar::ArmCompanionHover(HWND host,int id) {
    if(companionHoverHost==host && companionHoverId==id)return;
    CancelCompanionHover(companionHoverHost);
    if(!id || !style::companionBar || concealed)return;
    companionHoverHost=host;
    companionHoverId=id;
    if(HoverEnabled(HoverTarget(id)))SetTimer(host,kCompanionHoverTimer,420,nullptr);
}
void TopBar::CancelCompanionHover(HWND host) {
    if(!host || host!=companionHoverHost)return;
    KillTimer(host,kCompanionHoverTimer);
    companionHoverHost=nullptr;
    companionHoverId=0;
}
bool TopBar::InvokeCompanionHover(HWND host) {
    KillTimer(host,kCompanionHoverTimer);
    if(host!=companionHoverHost || GetCapture() || (GetAsyncKeyState(VK_LBUTTON)&0x8000))return true;
    POINT pointer{};
    if(!GetCursorPos(&pointer))return true;
    const int id=companionHoverId;
    const auto target=HoverTarget(id);
    if(!HoverEnabled(target) || (companionPanelOpen&&companionPanelOpen(target)))return true;
    const RECT rect=id==-1?CompanionSlotBounds():id==1?[&]{
        RECT source{};if(left)left->VisibleFootprint(source);return source;
    }():CompanionButtonBounds(id);
    if(!PtInRect(&rect,pointer))return true;
    companionOpeningFromHover=true;
    if(target==Panel::Home)ShowReferenceHome(true);
    else if(target==Panel::Output&&openCompanionOutput) {
        if(beforeCompanionOpen)beforeCompanionOpen(target);
        openCompanionOutput(rect);
    } else Press(id);
    companionOpeningFromHover=false;
    return true;
}
void TopBar::YieldCompanionPanels(CompanionPanel keep) {
    if(!style::companionBar)return;
    if(keep!=Panel::Home && keep!=Panel::Detail)ShowReferenceHome(false);
    if(keep!=Panel::Media && drop && drop->Visible())drop->Close();
    if(keep!=Panel::Media)HideActivities();
}
void TopBar::ReflowFromCalendar(const RECT& source,const RECT& visible) {
    externalSource=source;
    externalFootprint=visible;
    if(companionExternalFootprint)companionExternalFootprint(visible);
    UpdateCompanionOffsets();
}
void TopBar::ReflowFromHomeDetail(const RECT& visible) {
    if(EqualRect(&homeDetailFootprint,&visible))return;
    homeDetailFootprint=visible;
    UpdateCompanionOffsets();
}
void TopBar::ReflowFromStudio(bool rightWing, const RECT& visible) {
    auto& current=studioFootprints[rightWing?1:0];
    if (EqualRect(&current,&visible)) return;
    current=visible;
    UpdateCompanionOffsets();
}
RECT TopBar::ResolveBlockedSpace(const LONG& gap, const RECT& detail, auto& surface, const RECT& base,
    bool& leftSide, const LONG& width, auto& show, const LONG& lo, const LONG& hi) {
    if (lo+width>hi) {show(false);return RECT{};}
    const LONG preferred=leftSide?hi-width:lo;
    using Interval=std::pair<LONG,LONG>;
    std::vector<Interval> free{{lo,hi}};
    const auto avoid=[&](const RECT& blocked){
        if(IsRectEmpty(&blocked)||blocked.top>=base.bottom||blocked.bottom<=base.top)return;
        std::vector<Interval> next;
        for (auto [a,b]:free) {
            if (blocked.right+gap<=a || blocked.left-gap>=b) next.emplace_back(a,b);
            else {
                if(a<blocked.left-gap)next.emplace_back(a,blocked.left-gap);
                if(blocked.right+gap<b)next.emplace_back(blocked.right+gap,b);
            }
        }
        free=std::move(next);
    };
    avoid(externalFootprint);
    for (const auto& widget:studioFootprints) avoid(widget);
    avoid(detail);
    LONG x=preferred;
    LONG distance=LONG_MAX;
    for (auto [a,b]:free) {
        if(b-a<width)continue;
        const LONG candidate=std::clamp(preferred,a,b-width);
        if(std::abs(candidate-preferred)<distance){x=candidate;distance=std::abs(candidate-preferred);}
    }
    if(distance==LONG_MAX){show(false);return RECT{};}
    RECT at{};
    if (!GetWindowRect(surface.Handle(),&at)) return RECT{};
    if (at.left!=x)
        SetWindowPos(surface.Handle(),nullptr,x,base.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    show(true);
    return RECT{x,base.top,x+width,base.bottom};
}

void TopBar::OffsetSideGroup(const RECT& mon, const LONG& gap, const LONG& gutter, RECT& center,
    const RECT& detail, RECT& status) {
    const auto band=[&](Surface& surface,const RECT& base,bool leftSide){
        const LONG width=base.right-base.left;
        if(leftSide && calendarSourceHidden)return RECT{};
        auto& clipped=leftSide?companionClockClipped:companionControlsClipped;
        const auto show=[&](bool visible){
            if(visible && !clipped)return;
            clipped=!visible;
            surface.SetPresentation(visible?1.f:0.f,visible);
        };
        if(width<=1){show(false);return RECT{};}
        const LONG rightBegin=IsRectEmpty(&status)?center.right+gap:status.right+gap;
        const LONG lo=leftSide?mon.left+gutter:rightBegin;
        const LONG hi=leftSide?center.left-gap:mon.right-gutter;
        return ResolveBlockedSpace(gap, detail, surface, base, leftSide, width, show, lo, hi);
    };
    const RECT clock=band(*left,referenceLeftBase,true);
    const RECT clipboard=fixedSourceSuppressed?RECT{}:band(*right,referenceRightBase,false);
    RECT controls=clipboard;
    if(!IsRectEmpty(&status))UnionRect(&controls,&clipboard,&status);
    // Keep left and right widget lanes symmetric around the screen center when both wings have room,
    // and avoid shrinking/bouncing the right lane from its own expanding widget card.
    const LONG clockW=referenceLeftBase.right-referenceLeftBase.left;
    const LONG rawLeftEnd=std::max(mon.left+gutter,center.left-2*gap-clockW);
    const LONG rightBaseEnd=IsRectEmpty(&controls)?center.right+gap:std::max(center.right+gap,controls.right);
    const LONG rawRightStart=std::min(mon.right-gutter,rightBaseEnd+gap);
    LONG symLeftEnd=rawLeftEnd;
    LONG symRightStart=rawRightStart;
    if (IsRectEmpty(&studioFootprints[0]) && IsRectEmpty(&studioFootprints[1]) && !HomeInMotion()) {
        const LONG distL=std::max<LONG>(0,referenceCenter-rawLeftEnd);
        const LONG distR=std::max<LONG>(0,rawRightStart-referenceCenter);
        const LONG balanced=std::max(distL,distR);
        const LONG candLeft=referenceCenter-balanced;
        const LONG candRight=referenceCenter+balanced;
        const LONG minWing=LONG(std::lround(180.f*left->Scale()));
        if (candLeft-(mon.left+gutter)>=minWing && (mon.right-gutter)-candRight>=minWing) {
            symLeftEnd=candLeft;
            symRightStart=candRight;
        }
    }
    referenceWidgetLane={mon.left+gutter,referenceY,std::max(mon.left+gutter,symLeftEnd),referenceLeftBase.bottom};
    referenceWorldLane={std::min(mon.right-gutter,symRightStart),referenceY,mon.right-gutter,referenceRightBase.bottom};
    if(companionLaneGeometry)companionLaneGeometry(clock,controls,detail);
}

void TopBar::MoveCompanionSlot(const RECT& mon, const LONG& gap, RECT& center, const RECT& detail,
    const LONG& clipboardW, const LONG& rightEdge, RECT& status) {
    const LONG begin=std::min(rightEdge,std::max(mon.left,center.right+gap));
    RECT slot{begin,referenceY,std::max(begin,rightEdge-clipboardW-gap),referenceRightBase.bottom};
    const auto avoid=[&](const RECT& other){
        if(IsRectEmpty(&other)||other.top>=slot.bottom||other.bottom<=slot.top||
           other.right+gap<=slot.left||other.left-gap>=slot.right)return;
        const LONG before=other.left-gap-slot.left,after=slot.right-other.right-gap;
        if(before>=after)slot.right=std::max(slot.left,other.left-gap);
        else slot.left=std::min(slot.right,other.right+gap);
    };
    avoid(detail);
    avoid(externalFootprint);
    for(const auto& widget:studioFootprints)avoid(widget);
    status=placeCompanionDockStatus(slot);
}

void TopBar::UpdateCompanionOffsets() {
    if (!style::companionBar || concealed || !left || !right || IsRectEmpty(&referenceLeftBase)) return;
    MONITORINFO display{sizeof(display)};
    if (!GetMonitorInfoW(MonitorFromWindow(left->Handle(),MONITOR_DEFAULTTONEAREST),&display)) return;
    const RECT mon=display.rcMonitor;
    const float scale=left->Scale();
    const LONG gap=LONG(std::lround(8.f*scale));
    const LONG gutter=LONG(std::lround(std::clamp((mon.right-mon.left)/scale*.013f,6.f,18.f)*scale));
    // Follow the exact drawn silhouette, not the maximum design width. Both signs
    // matter: the empty 34-DIP dot pulls the adjacent controls toward the centre.
    RECT center=HomeInMotion()?referenceHomeBounds:RECT{};
    if (IsRectEmpty(&center)) {
        const LONG half=LONG(std::lround((referenceChipWidth>0?referenceChipWidth:referenceCompact)*scale*.5f));
        center={referenceCenter-half,referenceY,referenceCenter+half,referenceLeftBase.bottom};
    }
    if(!IsRectEmpty(&homeDetailFootprint) && homeDetailFootprint.top<referenceLeftBase.bottom &&
       homeDetailFootprint.bottom>referenceY){
        // During handoff both native owners can still be visible. Their common
        // top seam is reserved until the last real outline leaves it.
        if(HomeInMotion())UnionRect(&center,&center,&homeDetailFootprint);
        else center=homeDetailFootprint;
    } else if(!HomeInMotion() && !homeDetailOwnsSource)ExpandForSatellites(center);
    ReserveFinder(center,mon,gap,gutter);
    const RECT detail=FixedObstacle();
    const LONG clipboardW=referenceRightBase.right-referenceRightBase.left;
    const LONG rightEdge=mon.right-gutter;
    RECT status{};
    if(placeCompanionDockStatus) {
        MoveCompanionSlot(mon, gap, center, detail, clipboardW, rightEdge, status);
    }
    OffsetSideGroup(mon, gap, gutter, center, detail, status);
}
} // namespace otb