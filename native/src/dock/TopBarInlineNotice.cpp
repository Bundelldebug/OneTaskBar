// Universal API contract v15 adds NotificationMode. QueryInterface below is the runtime check.
#ifndef WINDOWS_FOUNDATION_UNIVERSALAPICONTRACT_VERSION
#define WINDOWS_FOUNDATION_UNIVERSALAPICONTRACT_VERSION 0xF0000
#endif
#include "dock/TopBar.h"
#include "gfx/Colours.h"
#include "dock/InlinePreview.h"
#include <shellapi.h>
#include <winstring.h>
#include <windows.ui.notifications.h>
#include <roapi.h>
#include "activity/OrielActivities.h"
#include "ui/ArtworkPalette.h"
#include "ui/Style.h"
#include <windowsx.h>
namespace otb {
namespace {
bool AcceptsInline(const std::wstring& appId) {
    // Fail closed on an inaccessible/secure desktop, DND/Focus, presentation mode, or disabled banners.
    HDESK input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if(!input)return false;
    wchar_t name[80]{};DWORD bytes=0;
    const bool interactive=GetUserObjectInformationW(input,UOI_NAME,name,sizeof(name),&bytes)&&!_wcsicmp(name,L"Default");
    CloseDesktop(input);
    if(!interactive)return false;
    QUERY_USER_NOTIFICATION_STATE presence{};
    if(FAILED(SHQueryUserNotificationState(&presence))||presence!=QUNS_ACCEPTS_NOTIFICATIONS)return false;
    namespace N=ABI::Windows::UI::Notifications;
    static constexpr wchar_t type[]=L"Windows.UI.Notifications.ToastNotificationManager";
    HSTRING_HEADER header{};HSTRING typeName=nullptr;
    Com<N::IToastNotificationManagerStatics5> statics;
    Com<N::IToastNotificationManagerForUser> manager;
    N::ToastNotificationMode mode{};
    if(FAILED(WindowsCreateStringReference(type,UINT32(std::size(type)-1),&header,&typeName))||
       FAILED(RoGetActivationFactory(typeName,__uuidof(N::IToastNotificationManagerStatics5),statics.PutVoid()))||
       FAILED(statics->GetDefault(manager.Put()))||!manager)return false;
    auto modern=manager.As<N::IToastNotificationManagerForUser3>();
    if(!modern||FAILED(modern->get_NotificationMode(&mode))||mode!=N::ToastNotificationMode_Unrestricted)return false;
    const auto enabled=[](const std::wstring& path,const wchar_t* key){
        DWORD v=0,cb=sizeof(v);
        auto rc=RegGetValueW(HKEY_CURRENT_USER,path.c_str(),key,RRF_RT_REG_DWORD,nullptr,&v,&cb);
        return rc==ERROR_FILE_NOT_FOUND||rc==ERROR_PATH_NOT_FOUND||(rc==ERROR_SUCCESS&&v!=0);
    };
    if(!enabled(L"Software\\Microsoft\\Windows\\CurrentVersion\\PushNotifications",L"ToastEnabled"))return false;
    if(appId.empty())return true;
    if(appId.size()>512||appId.find_first_of(L"\\/")!=std::wstring::npos)return false;
    const auto key=L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings\\"+appId;
    return enabled(key,L"Enabled")&&enabled(key,L"ShowBanners");
}
}
bool TopBar::InlineAllowed(const std::wstring& appId)const {
    return probe?probeInlineAllowed:AcceptsInline(appId);
}
bool TopBar::ShowInlineNotice(const NotificationFeed::Item& n) {
    if(!style::companionBar||concealed||!glance||!glance->Visible()||homeDetailOwnsSource)return false;
    // An open Home already owns the notification history. Device activity, an
    // existing notification-backed source, and the dedicated OTP card each speak once.
    if(referenceHome.goal>0||activity::oriel::OwnsCode(n.appId,n.id))return true;
    if(n.live.Ongoing()){
        for(const auto& a:activity::NotificationItems())if(a.notice&&a.notice->id==n.id&&a.notice->appId==n.appId)return true;
    }
    for(const auto& a:activities)if(a.notice&&a.notice->id==n.id&&a.notice->appId==n.appId)return true;
    if(!InlineAllowed(n.appId)){
        if(!inlineNotice.live.empty()){ClearInlineNotice();AnimateGlance();DrawGlance();}
        return true; // No fallback revealing the same notification on another surface.
    }
    if(!inlineNotice.Add(n,GetTickCount64()))return true;
    CancelSourceDrag();
    compactDownKey=0;
    if(GetCapture()==glance->Handle())ReleaseCapture();
    CancelCompanionHover(glance->Handle());
    KillTimer(glance->Handle(),kGlanceRest);
    UpdateInlineFace(&n);
    return true;
}
void TopBar::ClearInlineNotice(){
    if(inlinePressed&&glance&&GetCapture()==glance->Handle()){
        inlineEatRelease=true;ReleaseCapture();
    }
    inlineNotice.live.clear();inlineRow={};inlinePaintApp.clear();inlinePaintId=0;inlineSenderCount=0;inlinePressed=inlineHover=false;inlinePressApp.clear();inlinePressId=0;
    inlineLogo.Reset();inlineLogoSource.Reset();
    if(glance)KillTimer(glance->Handle(),inlineExpiryTimer);
}
void TopBar::UpdateInlineFace(const NotificationFeed::Item* current) {
    if(!glance)return;
    if(inlineNotice.live.empty()){ClearInlineNotice();AnimateGlance();DrawGlance();return;}
    const auto& n=inlineNotice.live.front();
    // Resolve only the active id from the already-authorized in-memory history. Do not copy
    // messages or notification artwork into waiting leases, localization caches, or width tokens.
    if(!current){
        const auto it=std::find_if(homeNotices.begin(),homeNotices.end(),[&](const auto& item){return item.id==n.id&&item.appId==n.appId;});
        if(it!=homeNotices.end())current=&*it;
    }
    auto title=inlineNotice.Caption();std::wstring detail;
    auto face=current&&current->logo?current->logo:n.appLogo;
    if(current&&!compact_notice::Sensitive(current->title,current->body)&&activity::oriel::FindCode(current->title,current->body).empty()){
        auto supplied=compact_notice::Line(current->title,72);
        detail=compact_notice::Line(current->body,144);
        if(!supplied.empty())title=std::move(supplied);
        else if(!detail.empty()&&!n.sender.empty())title=n.sender;
        if(current->picture)face=current->picture;
        else if(current->artwork)face=current->artwork;
    }
    const int count=int(std::count_if(inlineNotice.live.begin(),inlineNotice.live.end(),[&](const auto& e){return e.appId==n.appId&&e.sender==n.sender;}));
    const bool arrived=inlineRow.key.empty()||inlinePaintId!=n.id||inlinePaintApp!=n.appId;
    const bool changed=arrived||title!=inlineRow.title||detail!=inlineRow.detail||inlineLogoSource.Get()!=face.Get()||inlineSenderCount!=count;
    if(!changed)return;
    if(!InlineAllowed(n.appId)){ClearInlineNotice();AnimateGlance();DrawGlance();return;}
    inlinePaintApp=n.appId;inlinePaintId=n.id;inlineSenderCount=count;
    inlineRow={L"@incoming-notice",std::move(title),std::move(detail),"notification"};
    if(inlineLogoSource.Get()!=face.Get()||!face){
        inlineLogo.Reset();inlineLogoSource=face;
        auto tint=face?ArtworkPalette::Read(face.Get()).background:D2D1::ColorF(colour::kInlineNotice);
        // Maintain white text contrast even for nearly-white app imagery.
        const float f=std::min(1.f,.32f/std::max(.01f,.2126f*tint.r+.7152f*tint.g+.0722f*tint.b));
        inlineTone=D2D1::ColorF(tint.r*f,tint.g*f,tint.b*f,1.f);
    }
    // One deadline timer, not a busy animation loop. Retractions refresh the earliest lease.
    const auto first=std::min_element(inlineNotice.live.begin(),inlineNotice.live.end(),[](const auto& a,const auto& b){return a.until<b.until;});
    const auto now=GetTickCount64();
    SetTimer(glance->Handle(),inlineExpiryTimer,UINT(std::clamp<ULONGLONG>(first->until>now?first->until-now:1,1,900)),nullptr);
    if(!HomeInMotion()){if(arrived)AnimateGlance();DrawGlance();}
}
bool TopBar::CheckInlineLeaseExpiry(ULONGLONG now){
    if(inlineNotice.live.empty())return false;
    if(!InlineAllowed(inlineNotice.live.front().appId)){ClearInlineNotice();AnimateGlance();DrawGlance();return false;}
    if(inlineHover)inlineNotice.live.front().until=std::max(inlineNotice.live.front().until,now+2000);
    const auto total=inlineNotice.live.size();
    inlineNotice.Expire(now);
    if(total!=inlineNotice.live.size())UpdateInlineFace();
    if(!inlineNotice.live.empty()) {
        const auto until=std::min_element(inlineNotice.live.begin(),inlineNotice.live.end(),[](const auto& a,const auto& b){return a.until<b.until;})->until;
        SetTimer(glance->Handle(),inlineExpiryTimer,UINT(std::clamp<ULONGLONG>(until>now?until-now:1,1,900)),nullptr);
    }
    return !inlineNotice.live.empty();
}
bool TopBar::OpenInlineApp(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    if(inlineNotice.live.empty()||HomeInMotion())return false;
    if(message==WM_TIMER&&(wParam==kGlanceRest||wParam==kCompanionHoverTimer))return true;
    if(message==WM_MOUSEMOVE){
        if(!inlineHover){inlineHover=true;TRACKMOUSEEVENT e{sizeof(e),TME_LEAVE,glance->Handle(),0};TrackMouseEvent(&e);}
        return true;
    }
    if(message==WM_MOUSELEAVE){inlineHover=false;return true;}
    if(message==WM_KEYDOWN&&(wParam==VK_RETURN||wParam==VK_SPACE||wParam==VK_ESCAPE)){
        if(lParam&(1L<<30))return true;
        auto n=inlineNotice.live.front();
        ClearInlineNotice();AnimateGlance();DrawGlance();
        if(wParam!=VK_ESCAPE&&InlineAllowed(n.appId)&&openInlineNotice)openInlineNotice(n.appId,n.id);
        return true;
    }
    if(message==WM_MOUSEWHEEL)return true;
    if(message==WM_RBUTTONUP){ShowReferenceHome(true);return true;}
    if(message==WM_CAPTURECHANGED){inlinePressed=false;inlinePressApp.clear();return false;}
    if(message==WM_LBUTTONDOWN){
        auto& n=inlineNotice.live.front();
        inlinePressApp=n.appId;inlinePressId=n.id;inlinePressed=true;SetCapture(glance->Handle());return true;
    }
    if(message==WM_LBUTTONUP){
        auto n=inlineNotice.live.front();
        const float x=GET_X_LPARAM(lParam)/glance->Scale(),y=GET_Y_LPARAM(lParam)/glance->Scale();
        const bool open=inlinePressed&&GetCapture()==glance->Handle()&&x>=0&&x<glanceDrawWidth&&y>=0&&y<34&&n.id==inlinePressId&&n.appId==inlinePressApp;
        inlinePressed=false;if(GetCapture()==glance->Handle())ReleaseCapture();
        if(open){ClearInlineNotice();AnimateGlance();DrawGlance();if(InlineAllowed(n.appId)&&openInlineNotice)openInlineNotice(n.appId,n.id);}
        return true;
    }
    return false;
}

bool TopBar::InlineMessage(UINT m,WPARAM w,LPARAM l,LRESULT& r) {
    if(m==WM_LBUTTONDOWN)inlineEatRelease=false;
    if(m==WM_LBUTTONUP&&inlineEatRelease){inlineEatRelease=false;return true;}
    if((m==WM_SETTINGCHANGE||m==WM_DISPLAYCHANGE)&&!inlineNotice.live.empty()&&!InlineAllowed(inlineNotice.live.front().appId)){
        ClearInlineNotice();AnimateGlance();DrawGlance();return false;
    }
    if(m==WM_TIMER&&w==inlineExpiryTimer){
        if(!CheckInlineLeaseExpiry(GetTickCount64()))KillTimer(glance->Handle(),inlineExpiryTimer);
        r=0;return true;
    }
    return OpenInlineApp(m, w, l);
}
}
