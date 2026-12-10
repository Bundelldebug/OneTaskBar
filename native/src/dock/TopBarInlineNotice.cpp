#include "dock/TopBar.h"
#include "activity/OrielActivities.h"
#include "ui/ArtworkPalette.h"
#include "ui/Style.h"
#include <windowsx.h>
namespace otb {
bool TopBar::ShowInlineNotice(const NotificationFeed::Item& n) {
    if(!style::companionBar||concealed||!glance||!glance->Visible()||homeDetailOwnsSource)return false;
    // An open Home already owns the notification history. Device activity, an
    // existing notification-backed source, and the dedicated OTP card each speak once.
    if(referenceHome.goal>0||activity::oriel::OwnsCode(n.appId,n.id))return true;
    if(n.live.Ongoing()){
        for(const auto& a:activity::NotificationItems())if(a.notice&&a.notice->id==n.id&&a.notice->appId==n.appId)return true;
    }
    for(const auto& a:activities)if(a.notice&&a.notice->id==n.id&&a.notice->appId==n.appId)return true;
    if(!inlineNotice.Add(n,GetTickCount64()))return true;
    CancelSourceDrag();
    compactDownKey=0;
    if(GetCapture()==glance->Handle())ReleaseCapture();
    CancelCompanionHover(glance->Handle());
    KillTimer(glance->Handle(),81);
    UpdateInlineFace();
    return true;
}
void TopBar::ClearInlineNotice(){
    if(inlinePressed&&glance&&GetCapture()==glance->Handle()){
        inlineEatRelease=true;ReleaseCapture();
    }
    inlineNotice.live.clear();inlineRow={};inlinePressed=inlineHover=false;inlinePressApp.clear();inlinePressId=0;
    inlineLogo.Reset();inlineLogoSource.Reset();
    if(glance)KillTimer(glance->Handle(),inlineExpiryTimer);
}
void TopBar::UpdateInlineFace() {
    if(!glance)return;
    if(inlineNotice.live.empty()){ClearInlineNotice();AnimateGlance();DrawGlance();return;}
    const auto& n=inlineNotice.live.front();
    inlineRow={L"@incoming-notice",inlineNotice.Caption(),L"","notification"};
    if(inlineLogoSource.Get()!=n.appLogo.Get()||!n.appLogo){
        inlineLogo.Reset();inlineLogoSource=n.appLogo;
        inlineTone=n.appLogo?ArtworkPalette::Read(n.appLogo.Get()).background:D2D1::ColorF(0x28466A);
    }
    // One deadline timer, not a busy animation loop. Retractions refresh the earliest lease.
    const auto first=std::min_element(inlineNotice.live.begin(),inlineNotice.live.end(),[](const auto& a,const auto& b){return a.until<b.until;});
    const auto now=GetTickCount64();
    SetTimer(glance->Handle(),inlineExpiryTimer,UINT(std::clamp<ULONGLONG>(first->until>now?first->until-now:1,1,7000)),nullptr);
    if(!HomeInMotion()){AnimateGlance();DrawGlance();}
}
bool TopBar::CheckInlineLeaseExpiry(ULONGLONG now){
    if(inlineNotice.live.empty())return false;
    if(inlineHover)inlineNotice.live.front().until=std::max(inlineNotice.live.front().until,now+2000);
    const auto total=inlineNotice.live.size();
    inlineNotice.Expire(now);
    if(total!=inlineNotice.live.size())UpdateInlineFace();
    else {
        const auto until=std::min_element(inlineNotice.live.begin(),inlineNotice.live.end(),[](const auto& a,const auto& b){return a.until<b.until;})->until;
        SetTimer(glance->Handle(),inlineExpiryTimer,UINT(std::clamp<ULONGLONG>(until>now?until-now:1,1,7000)),nullptr);
    }
    return !inlineNotice.live.empty();
}
bool TopBar::InlineMessage(UINT m,WPARAM w,LPARAM l,LRESULT& r) {
    if(m==WM_LBUTTONDOWN)inlineEatRelease=false;
    if(m==WM_LBUTTONUP&&inlineEatRelease){inlineEatRelease=false;return true;}
    if(m==WM_TIMER&&w==inlineExpiryTimer){
        if(!CheckInlineLeaseExpiry(GetTickCount64()))KillTimer(glance->Handle(),inlineExpiryTimer);
        r=0;return true;
    }
    if(inlineNotice.live.empty()||HomeInMotion())return false;
    if(m==WM_TIMER&&(w==81||w==kCompanionHoverTimer))return true;
    if(m==WM_MOUSEMOVE){
        if(!inlineHover){inlineHover=true;TRACKMOUSEEVENT e{sizeof(e),TME_LEAVE,glance->Handle(),0};TrackMouseEvent(&e);}
        return true;
    }
    if(m==WM_MOUSELEAVE){inlineHover=false;return true;}
    if(m==WM_MOUSEWHEEL)return true;
    if(m==WM_RBUTTONUP){ShowReferenceHome(true);return true;}
    if(m==WM_CAPTURECHANGED){inlinePressed=false;inlinePressApp.clear();return false;}
    if(m==WM_LBUTTONDOWN){
        auto& n=inlineNotice.live.front();
        inlinePressApp=n.appId;inlinePressId=n.id;inlinePressed=true;SetCapture(glance->Handle());return true;
    }
    if(m==WM_LBUTTONUP){
        auto n=inlineNotice.live.front();
        const float x=GET_X_LPARAM(l)/glance->Scale(),y=GET_Y_LPARAM(l)/glance->Scale();
        const bool open=inlinePressed&&GetCapture()==glance->Handle()&&x>=0&&x<glanceDrawWidth&&y>=0&&y<34&&n.id==inlinePressId&&n.appId==inlinePressApp;
        inlinePressed=false;if(GetCapture()==glance->Handle())ReleaseCapture();
        if(open){ClearInlineNotice();AnimateGlance();DrawGlance();if(openInlineNotice)openInlineNotice(n.appId,n.id);}
        return true;
    }
    return false;
}
}
