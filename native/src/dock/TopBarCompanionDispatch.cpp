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
void TopBar::ReflowFromStudio(const RECT& source,const RECT& visible) {
    studioSource=source;
    studioFootprint=visible;
    UpdateCompanionOffsets();
}
void TopBar::UpdateCompanionOffsets() {
    if(!style::companionBar || concealed || !left || !right || IsRectEmpty(&referenceLeftBase))return;
    RECT mon{};
    MONITORINFO display{sizeof(display)};
    if(GetMonitorInfoW(MonitorFromWindow(left->Handle(),MONITOR_DEFAULTTONEAREST),&display))mon=display.rcMonitor;
    else return;
    // Keep each real hit surface with its paint; independent top rows must move, not fake a slide in their content.
    const int gap=MulDiv(8,GetDpiForWindow(left->Handle()),96);
    auto shift=[&](Surface& surface,const RECT& base,int fromHome){
        const int width=base.right-base.left;
        if(width<=1)return;
        LONG x=base.left+fromHome;
        const auto avoid=[&](const RECT& source,const RECT& obstacle) {
            RECT shared{};
            if(IsRectEmpty(&obstacle)||IntersectRect(&shared,&source,&base)||obstacle.top>=base.bottom||obstacle.bottom<=base.top)return;
            if(x+width+gap<=obstacle.left||x>=obstacle.right+gap)return;
            const LONG low=obstacle.left-width-gap,high=obstacle.right+gap;
            if(low<mon.left)x=high;
            else if(high+width>mon.right)x=low;
            else x=std::abs(x-low)<=std::abs(x-high)?low:high;
        };
        avoid(externalSource,externalFootprint);
        avoid(studioSource,studioFootprint);
        x=std::clamp(x,mon.left,std::max(mon.left,mon.right-width));
        RECT current{};if(GetWindowRect(surface.Handle(),&current)&&current.left!=x)
            SetWindowPos(surface.Handle(),nullptr,x,base.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    };
    shift(*left,referenceLeftBase,-referenceShift);
    shift(*right,referenceRightBase,referenceShift);
}
} // namespace otb