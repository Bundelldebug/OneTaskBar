#include "dock/TopBar.h"

#include "activity/OrielActivities.h"
#include "dock/Dock.h"
#include "dock/BarWidgets.h"
#include "dock/MediaDrop.h"
#include "gfx/FrameClock.h"
#include "shell/AppWindows.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Style.h"

#include <algorithm>
#include <cmath>
#include <windowsx.h>

namespace otb {
namespace {
constexpr float kTop = 8, kHeight = 34, kGap = 8, kHomeWidth = 438, kHomeHeight = 589;
constexpr int kReferenceClock = 1;
constexpr UINT_PTR kHomeLeave = 83;

D2D1_COLOR_F White(float a = 1) { return D2D1::ColorF(0xFFFFFF, a); }

void Round(ID2D1DeviceContext* c, D2D1_RECT_F r, float radius, D2D1_COLOR_F ink) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    Com<ID2D1SolidColorBrush> b;
    if (SUCCEEDED(c->CreateSolidColorBrush(ink,b.Put())))
        c->FillRoundedRectangle(D2D1::RoundedRect(r,radius,radius),b.Get());
}

void Label(ID2D1DeviceContext* c, const std::wstring& s, float size, D2D1_RECT_F r, float opacity = 1,
          Align alignment = Align::Leading, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_SEMI_BOLD) {
    draw::Label(c,s,size,weight,alignment,r,White(opacity),false);
}

std::wstring Time(const SYSTEMTIME& now, bool suffix = false) {
    wchar_t result[64]{};
    GetTimeFormatEx(loc::Locale(),0,&now,suffix ? L"h:mm tt" : L"h:mm",result,64);
    return result;
}

std::wstring Day(const SYSTEMTIME& now, const wchar_t* format) {
    wchar_t result[64]{};
    GetDateFormatEx(loc::Locale(),0,&now,format,result,64,nullptr);
    return result;
}

const wchar_t* Name(const wchar_t* ko, const wchar_t* en, const wchar_t* ja, const wchar_t* zh) {
    return loc::Say(ko,en,ja,zh);
}

D2D1_COLOR_F Film(bool hovered = false) {
    return D2D1::ColorF(hovered ? 0x222023 : 0x100B0A,hovered ? .92f : .82f);
}

void Gradient(ID2D1DeviceContext* c,D2D1_RECT_F r,float corner) {
    D2D1_GRADIENT_STOP stops[] = {
        {0,D2D1::ColorF(0x170E0D,.96f)}, {.35f,D2D1::ColorF(0x212633,.98f)},
        {.64f,D2D1::ColorF(0x222A37,.97f)}, {1,D2D1::ColorF(0x111013,.99f)}
    };
    Com<ID2D1GradientStopCollection> colors;
    Com<ID2D1LinearGradientBrush> brush;
    if(SUCCEEDED(c->CreateGradientStopCollection(stops,4,colors.Put())) &&
       SUCCEEDED(c->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties({r.left,r.top},{r.right,r.bottom}),colors.Get(),brush.Put())))
        c->FillRoundedRectangle(D2D1::RoundedRect(r,corner,corner),brush.Get());
}

std::wstring OneTodo() {
    Json j;
    if (data::Load(L"fullscreen-todo.json",j))
        for (const auto& v:j.Items()) if (!v.String().empty()) return v.String();
    return {};
}

void Mark(ID2D1DeviceContext* c,const char* kind,float x,float y,float size,D2D1_COLOR_F color) {
    glyphs::Draw(c,kind,color,D2D1::Point2F(x,y),size);
}
}

void TopBar::LayoutReference(const RECT& monitor,const SYSTEMTIME& now) {
    const HMONITOR display=MonitorFromRect(&monitor,MONITOR_DEFAULTTOPRIMARY);
    for(auto* item:{left.get(),right.get(),glance.get(),referenceApps.get()}) item->UseMonitorDpi(display);
    const float s=right->Scale();
    const float available=(monitor.right-monitor.left)/s;
    const float half=available/2;
    const float compact=std::clamp(available*.15f,124.f,282.f);
    const float outer=std::clamp(available*.045f,8.f,104.f);
    const float safe=std::min(available*.265f,kHomeWidth/2+6);
    const float seam=compact/2;
    referenceCenter=(monitor.left+monitor.right)/2;
    referenceY=monitor.top+int(std::lround(kTop*s));
    referenceLimit=std::max(124.f,std::min(kHomeWidth,available-148));
    referenceHeight=std::max(180.f,std::min(kHomeHeight,(monitor.bottom-monitor.top)/s-62));
    referenceCompact=compact;
    referenceDay=Day(now,L"ddd");
    referenceTime=Time(now);
    WeatherReport weather;
    referenceWeather=Weather::Instance().Current(weather) ? std::to_wstring(int(std::lround(weather.temperature)))+L"\u00B0" : L"";
    float status=21+draw::TextWidth(referenceTime,14.f,DWRITE_FONT_WEIGHT_BOLD)+
        draw::TextWidth(referenceDay,13.f,DWRITE_FONT_WEIGHT_SEMI_BOLD)+12;
    if(!referenceWeather.empty()) status+=45;
    if(batteryLevel>=0) status+=57;
    status=std::clamp(status,72.f,std::max(72.f,half-seam-8));
    leftParts={{kReferenceClock,0,status}};
    const auto place=[&](Surface& item,float x,float width){
        RECT desired{monitor.left+LONG(std::lround(x*s)),referenceY,0,referenceY+LONG(std::lround(kHeight*s))},old{};
        desired.right=desired.left+LONG(std::lround(width*s));
        if(!GetWindowRect(item.Handle(),&old) || !EqualRect(&old,&desired))
            item.Place(desired.left,desired.top,desired.right-desired.left,desired.bottom-desired.top);
    };
    // At rest the capsules sit just off the center; the home panel pushes only these adjacent lanes.
    const float leftAt=std::max(0.f,half-seam-kGap-status);
    place(*left,leftAt,status);
    const float appsAt=half+seam+kGap;
    const float rightBudget=std::max(0.f,available-outer-(half+safe+kGap));
    const float rightStatus=rightBudget>=375.f ? 149.f : rightBudget>=250.f ? 110.f : 0.f;
    const size_t visible=std::min({referencePins.size(),size_t(5),size_t(std::max(0.f,(rightBudget-rightStatus-60)/33.f))});
    referenceShown=visible;
    const float width=40+float(visible)*33;
    place(*referenceApps,appsAt,width);
    if(!referenceApps->Visible()) referenceApps->Show();
    const float quickAt=appsAt+width+kGap;
    const float trayWidth=std::max(0.f,rightStatus-105.f);
    parts.clear();
    referenceWorld=!referenceZone.empty() && rightBudget>440 ? BarWidgets::WorldCapsule(referenceZone) : L"";
    referenceShowQuick=rightStatus>0;
    if(referenceShowQuick){
        // Reuse the native notice / tray / quick handlers and the mirror source, but remove legacy gray subcapsules.
        parts={{5,0,38},{6,38,24},{7,62,43}};
        const float pinned=pinnedTray.Layout(105,trayWidth,false,kHeight);
        float rightWidth=105+pinned;
        if(!referenceWorld.empty()){
            const float worldWidth=43+draw::TextWidth(referenceWorld,14,DWRITE_FONT_WEIGHT_SEMI_BOLD);
            if(width+kGap+rightWidth+kGap+worldWidth<rightBudget){
                parts.push_back({8,rightWidth+kGap,worldWidth});
                rightWidth+=kGap+worldWidth;
            }else referenceWorld.clear();
        }
        place(*right,quickAt,rightWidth);
        right->SetInputArea(D2D1::RectF(0,0,rightWidth,kHeight));
    }else{
        pinnedTray.Layout(0,0,false,kHeight);
        place(*right,quickAt,1);
        right->SetInputArea(D2D1::RectF(0,0,0,0));
    }
    const int start=monitor.left+int(std::lround(outer*s));
    const int end=monitor.left+int(std::lround((leftAt-kGap)*s));
    referenceWidgetLane=RECT{start,referenceY,end,referenceY+LONG(std::lround(kHeight*s))};
    GetWindowRect(left->Handle(),&referenceLeftBase);
    GetWindowRect(right->Handle(),&referenceRightBase);
    GetWindowRect(referenceApps->Handle(),&referenceAppsBase);
    if(!HomeInMotion())ShiftReferenceLanes(0);
    DrawReferenceStatus();
    DrawReferenceApps();
    LayoutGlance(monitor);
    DrawReferenceRight();
}

void TopBar::DrawReferenceStatus() {
    if(concealed || leftParts.empty()) return;
    const float width=leftParts.front().width;
    left->Draw([&](ID2D1DeviceContext* c){
        const float mid=kHeight/2;
        Round(c,{0,0,width,kHeight},mid,Film(hover==kReferenceClock));
        float x=12;
        float dw=draw::TextWidth(referenceDay,13.f,DWRITE_FONT_WEIGHT_SEMI_BOLD);
        Label(c,referenceDay,13,{x,0,x+dw+1,kHeight},.57f);
        x+=dw+7;
        float tw=draw::TextWidth(referenceTime,14,DWRITE_FONT_WEIGHT_BOLD);
        Label(c,referenceTime,14,{x,0,x+tw+2,kHeight},1,Align::Leading,DWRITE_FONT_WEIGHT_BOLD);
        x+=tw+10;
        if(!referenceWeather.empty() && x+36<width){
            Round(c,{x,mid-1,x+15,mid+5},3,White(.88f));
            Round(c,{x+3,mid-5,x+11,mid+4},4,White(.88f));
            x+=18;
            Label(c,referenceWeather,13,{x,0,x+26,kHeight});x+=25;
        }
        if(batteryLevel>=0 && x+44<=width){
            Label(c,std::to_wstring(batteryLevel),13,{x,0,x+24,kHeight});
            Round(c,{x+24,mid-6,x+45,mid+6},4,White(.36f));
            Round(c,{x+26,mid-4,x+43,mid+4},3,Film());
            if(batteryLevel>0)Round(c,{x+26,mid-4,x+26+17*batteryLevel/100.f,mid+4},3,White());
            Round(c,{x+46,mid-2,x+48,mid+2},1,White(.55f));
        }
    });
}

void TopBar::ReloadReferencePins() {
    if(!style::companionBar) return;
    referencePins=LoadDockPins();
    const auto settings=Json::ReadFile(LegacyDataFolder()+L"\\settings.json");
    const auto list=L","+settings["TopBarWidgets"].String(L"system,weather,world")+L",";
    referenceZone=list.find(L",world,")!=std::wstring::npos?settings["BarWidgetZone"].String(L"UTC"):L"";
    const auto limit=std::min<size_t>(5,referencePins.size());
    std::vector<std::pair<std::wstring,int>> want;
    for(size_t i=0;i<limit;++i) want.push_back({DockIconSource(referencePins[i]),32});
    Icons::Prefetch(want);
}

void TopBar::DrawReferenceApps() {
    if(!referenceApps || !referenceApps->Visible() || concealed) return;
    referenceApps->Draw([&](ID2D1DeviceContext* c){
        const float width=40+33*float(referenceShown), mid=kHeight/2;
        Round(c,{0,0,width,kHeight},mid,Film());
        if(referenceAppHover==0)Round(c,{5,4,34,30},9,White(.10f));
        for(int i=0;i<4;++i){
            const float x=10+9*(i%2),y=8+9*(i/2);
            Round(c,{x,y,x+8,y+8},.55f,D2D1::ColorF(i%2 ? 0x35AAF3 : 0x129FE5));
        }
        for(size_t i=0;i<referenceShown;++i){
            const float at=36+float(i)*33;
            if(referenceAppHover==int(i+1))Round(c,{at,3,at+32,31},9,White(.11f));
            const auto& pin=referencePins[i];
            auto icon=Icons::Get(c,DockIconSource(pin),32,DockIconIdentity(pin),false);
            if(icon)c->DrawBitmap(icon,{at+5,6,at+27,28});
            else Mark(c,"apps",at+16,mid,17,White(.68f));
        }
    });
}

void TopBar::DrawReferenceRight() {
    if(concealed || !referenceShowQuick) return;
    right->Draw([&](ID2D1DeviceContext* c){
        constexpr float mid=kHeight/2;
        Round(c,{0,0,60,kHeight},mid,Film());
        Round(c,{64,0,105+pinnedTray.Length(),kHeight},mid,Film());
        Mark(c,"notification",18,mid,17,White(hover==5?1.f:.80f));
        if(!noticeIcons.empty()){
            Round(c,{25,9,31,15},3,D2D1::ColorF(0xE58D78));
        }
        Mark(c,"chevron",46,mid,10,White(hover==6?1.f:.64f));
        Mark(c,muted?"mute":"volume",84,mid,17,White(hover==7?1.f:.88f));
        pinnedTray.Draw(c,White());
        if(!referenceWorld.empty()&&!parts.empty()&&parts.back().id==8){
            const auto& world=parts.back();
            Round(c,{world.left,0,world.left+world.width,kHeight},mid,Film(hover==8));
            Mark(c,"internet",world.left+17,mid,16,D2D1::ColorF(0x36A1FA));
            Label(c,referenceWorld,14,{world.left+31,0,world.left+world.width-10,kHeight},.92f);
        }
    });
}

bool TopBar::ReferenceAppsMessage(UINT m,WPARAM,LPARAM l,LRESULT& result) {
    if(!style::companionBar) return false;
    if(m==WM_MOUSEACTIVATE){result=MA_NOACTIVATE;return true;}
    const float x=GET_X_LPARAM(l)/referenceApps->Scale();
    const int i=x<36?0:1+int((x-36)/33);
    if(m==WM_MOUSEMOVE){
        if(referenceAppHover<0){TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,referenceApps->Handle(),0};TrackMouseEvent(&track);}
        if(referenceAppHover!=i){referenceAppHover=i;DrawReferenceApps();}
        return true;
    }
    if(m==WM_MOUSELEAVE){referenceAppHover=-1;referenceAppPressed=-1;DrawReferenceApps();return true;}
    if(m==WM_LBUTTONDOWN){referenceAppPressed=i;return true;}
    if(m==WM_LBUTTONUP){
        const int pressed=referenceAppPressed;referenceAppPressed=-1;
        if(i!=pressed)return true;
        if(i==0){if(openApps)openApps();}
        else if(size_t(i)<=referenceShown){const auto& pin=referencePins[i-1];LaunchApp(pin.appId,pin.target.empty()?pin.executable:pin.target);}
        return true;
    }
    return false;
}

void TopBar::ShiftReferenceLanes(float delta) {
    const int shift=int(std::lround(std::max(0.f,delta)*glance->Scale()));
    const auto shiftWindow=[](Surface& s,const RECT& base,int amount){
        RECT current{};GetWindowRect(s.Handle(),&current);
        const int x=base.left+amount;
        if(current.left!=x)SetWindowPos(s.Handle(),nullptr,x,base.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    };
    shiftWindow(*left,referenceLeftBase,-shift);
    shiftWindow(*right,referenceRightBase,shift);
    shiftWindow(*referenceApps,referenceAppsBase,shift);
    const int movement=shift-referenceShift;
    if(movement && slideCompanionWidgets)slideCompanionWidgets(-movement);
    referenceShift=shift;
}

bool TopBar::HomeInMotion()const {return referenceHome.goal>0 || referenceHome.moving;}

void TopBar::ShowReferenceHome(bool open,bool hold) {
    if(!style::companionBar || concealed) return;
    referenceHeld=hold && open;
    if(open){
        if(drop && drop->Visible()) drop->HideNow();
        HideActivities();
        referenceTodo=OneTodo();
        const auto stash=activity::oriel::Stash();
        referenceStash=stash.size();
        referenceHomeAway=0;
        SetTimer(glance->Handle(),kHomeLeave,70,nullptr);
    }
    referenceHome.Target(open,style::Animations());
    if(!referenceHome.moving){
        if(open)DrawReferenceHome();
        else {KillTimer(glance->Handle(),kHomeLeave);Layout();}
        return;
    }
    FrameClock::Instance().Run(&referenceHome,[this](double dt){
        if(concealed || !style::companionBar)return false;
        const bool moving=referenceHome.Step(dt*style::Pace());
        if(HomeInMotion())DrawReferenceHome();
        else {KillTimer(glance->Handle(),kHomeLeave);Layout();}
        return moving;
    });
    DrawReferenceHome();
}

void TopBar::DrawReferenceHome() {
    const float s=glance->Scale();
    const float w=referenceLimit,h=referenceHeight;
    const float hostW=w+28,hostH=h+58;
    const int x=referenceCenter-int(std::lround(hostW*s/2));
    const int pw=int(std::lround(hostW*s)),ph=int(std::lround(hostH*s));
    RECT current{};GetWindowRect(glance->Handle(),&current);
    if(current.left!=x || current.top!=referenceY || current.right-current.left!=pw || current.bottom-current.top!=ph){
        glance->Place(x,referenceY,pw,ph);
    }
    glance->ResetElasticPose();
    const float compact=referenceChipWidth>0?referenceChipWidth:referenceCompact;
    const auto pose=companion_motion::Panel(float(referenceHome.value),0,compact,kHeight,w,h);
    const float cx=hostW/2;
    const float width=std::min(hostW,std::max(72.f,pose.w)),height=std::min(hostH,std::max(27.f,pose.h));
    const D2D1_RECT_F shape{cx-width/2,0,cx+width/2,height};
    ShiftReferenceLanes((width-referenceCompact)*.50f);
    const float ink=float(referenceHome.Ink());
    const float corner=std::min(29.f,height*.5f);
    glance->SetInputArea(shape);
    referenceHomeBounds={x+LONG(std::floor(shape.left*s)),referenceY,x+LONG(std::ceil(shape.right*s)),referenceY+LONG(std::ceil(height*s))};
    if(!glance->Visible())glance->Show();
    glance->Draw([&](ID2D1DeviceContext* c){
        if(ink<.01f && height<kHeight+5)Round(c,shape,corner,Film());
        else Gradient(c,shape,corner);
        if(ink<.005f)return;
        c->PushAxisAlignedClip({shape.left+8,0,shape.right-8,shape.bottom-7},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        // Design coordinates stay fixed during the spring. Clip reveals them instead of stretching type and album art.
        const float left=cx-w/2+18,right=cx+w/2-18,mid=(left+right)/2;
        SYSTEMTIME now{};GetLocalTime(&now);
        const auto greeting=now.wHour<12?Name(L"좋은 아침",L"Good morning",L"おはようございます",L"早上好"):
            now.wHour<18?Name(L"좋은 오후",L"Good afternoon",L"こんにちは",L"下午好"):Name(L"좋은 저녁",L"Good evening",L"こんばんは",L"晚上好");
        Label(c,greeting,21,{left,14,right-120,44},ink,Align::Leading,DWRITE_FONT_WEIGHT_BOLD);
        Label(c,Day(now,L"ddd, MMM d"),13,{left,40,right-108,62},.60f*ink);
        Label(c,Time(now,true),24,{right-125,16,right,60},ink,Align::Trailing,DWRITE_FONT_WEIGHT_BOLD);
        const float mediaTop=75;
        const auto art=D2D1::RectF(left,mediaTop,left+62,mediaTop+62);
        if(media.cover && glanceArtSource.Get()!=media.cover.Get()) {
            glanceArt.Reset();glanceArtSource=media.cover;
            c->CreateBitmapFromWicBitmap(media.cover.Get(),nullptr,glanceArt.Put());
        }
        if(glanceArt && media.cover && glanceArtSource.Get()==media.cover.Get())draw::Cover(c,glanceArt.Get(),art,12);
        else {Round(c,art,12,White(.085f*ink));Mark(c,"headphones",left+31,mediaTop+31,24,White(.62f*ink));}
        Label(c,media.active?media.title:Name(L"재생 중인 미디어 없음",L"Nothing playing",L"再生中のメディアなし",L"没有正在播放的媒体"),
            16,{left+76,mediaTop,right-116,mediaTop+24},ink);
        Label(c,media.artist,14,{left+76,mediaTop+22,right-116,mediaTop+44},.63f*ink);
        for(int i=0;i<3;++i){
            const bool active=i==0?media.canPrevious:i==1?media.canPlay:media.canNext;
            Mark(c,i==0?"previous":i==1?(media.playing?"pause":"play"):"next",right-100+i*42,mediaTop+30,20,White((active?1.f:.28f)*ink));
        }
        if(media.active && media.duration>0){
            const float start=left+76,end=right-120,y=mediaTop+53;
            Round(c,{start,y,end,y+5},2.5f,White(.18f*ink));
            Round(c,{start,y,start+(end-start)*float(std::clamp(media.Current()/media.duration,0.,1.)),y+5},2.5f,White(.83f*ink));
        }
        auto tile=[&](float x,float y,float end,const char* icon,const std::wstring& label,const std::wstring& summary){
            Round(c,{x,y,end,y+67},17,White(.073f*ink));
            Mark(c,icon,x+19,y+19,13,White(.64f*ink));
            Label(c,label,13,{x+34,y+6,end-10,y+31},.66f*ink);
            Label(c,summary,15,{x+14,y+32,end-14,y+59},.91f*ink);
        };
        activity::Item timer;
        const bool countdown=activity::oriel::CurrentCountdown(timer);
        tile(left,152,mid-4,"timer",Name(L"타이머",L"Timer",L"タイマー",L"计时器"),
            countdown && timer.kind!=activity::Kind::Focus?activity::Text(timer):Name(L"타이머 열기",L"Open timer",L"タイマーを開く",L"打开计时器"));
        tile(mid+4,152,right,"focus",Name(L"집중",L"Focus",L"集中",L"专注"),
            countdown && timer.kind==activity::Kind::Focus?activity::Text(timer):Name(L"25분 집중 시작",L"Start a 25-minute session",L"25分の集中を開始",L"开始 25 分钟专注"));
        tile(left,228,right,"folder",Name(L"보관함",L"Stash",L"保管庫",L"暂存"),
            referenceStash?std::to_wstring(referenceStash):Name(L"비어 있음",L"Empty",L"空",L"空"));
        tile(left,304,right,"apps",Name(L"레이아웃",L"Layouts",L"レイアウト",L"布局"),
            Name(L"창 맞춤 설정",L"Snap settings",L"スナップ設定",L"贴靠设置"));
        tile(left,380,mid-4,"check",Name(L"할 일",L"To do",L"やること",L"待办"),
            referenceTodo.empty()?Name(L"등록된 할 일 없음",L"No to-dos",L"やることなし",L"没有待办"):referenceTodo);
        tile(mid+4,380,right,"notification",Name(L"알림",L"Notifications",L"通知",L"通知"),
            noticeIcons.empty()?Name(L"새 알림 없음",L"No recent notifications",L"新着通知なし",L"没有新通知"):std::to_wstring(noticeIcons.size()));
        Round(c,{left,456,right,569},17,White(.076f*ink));
        Mark(c,"calendar",left+18,477,13,D2D1::ColorF(0xA3CCFF,ink));
        Label(c,Name(L"오늘",L"Today",L"今日",L"今天"),13,{left+33,462,right-12,490},.72f*ink);
        Mark(c,"chevron",right-19,477,13,White(.6f*ink));
        FILETIME ft{};SystemTimeToFileTime(&now,&ft);
        ULARGE_INTEGER f{};f.LowPart=ft.dwLowDateTime;f.HighPart=ft.dwHighDateTime;
        for(int i=0;i<7;++i){
            const auto dayTicks=864000000000LL*(i-now.wDayOfWeek);
            ULARGE_INTEGER v{};v.QuadPart=ULONGLONG(LONGLONG(f.QuadPart)+dayTicks);
            FILETIME at{v.LowPart,v.HighPart};SYSTEMTIME d{};FileTimeToSystemTime(&at,&d);
            const float col=(right-left-16)/7,x=left+8+i*col;
            if(i==now.wDayOfWeek)Round(c,{x+3,490,x+col-3,555},14,White(.095f*ink));
            Label(c,Day(d,L"ddd"),11,{x,492,x+col,514},.63f*ink,Align::Center);
            if(i==now.wDayOfWeek)Round(c,{x+col/2-14,516,x+col/2+14,544},14,D2D1::ColorF(0xD18C75,ink));
            Label(c,std::to_wstring(d.wDay),14,{x,515,x+col,544},ink,Align::Center,DWRITE_FONT_WEIGHT_BOLD);
        }
        c->PopAxisAlignedClip();
    });
}

bool TopBar::ReferenceHomeMessage(UINT m,WPARAM w,LPARAM l,LRESULT& r) {
    if(m==WM_TIMER && w==kHomeLeave){
        POINT at{};GetCursorPos(&at);
        if(PtInRect(&referenceHomeBounds,at)){
            referenceHomeAway=0;
            if(referenceHome.goal==0 && referenceHome.moving)ShowReferenceHome(true);
        } else if(referenceHome.goal>0 && !referenceHeld){
            const auto now=GetTickCount64();
            if(!referenceHomeAway)referenceHomeAway=now;
            else if(now-referenceHomeAway>160)ShowReferenceHome(false);
        }
        return true;
    }
    if(!HomeInMotion())return false;
    switch(m){
    case WM_MOUSEACTIVATE:r=MA_NOACTIVATE;return true;
    case WM_MOUSEMOVE:return true;
    case WM_MOUSELEAVE:return true;
    case WM_RBUTTONUP:ShowReferenceHome(false);return true;
    case WM_LBUTTONUP:{
        if(referenceHome.Ink()<.8)return true;
        const float s=glance->Scale(),x=GET_X_LPARAM(l)/s-14,y=GET_Y_LPARAM(l)/s,w=referenceLimit;
        if(y<63){ShowReferenceHome(false);return true;}
        if(y>=79 && y<135 && x>w-137 && !probe){
            if(x<w-96 && media.canPrevious)session->Previous();
            else if(x<w-54 && media.canPlay)session->PlayPause();
            else if(x>=w-54 && media.canNext)session->Next();
        } else if(y>=152 && y<219) {
            if(x<w/2)activity::OpenClock();
            else {activity::Item t;if(activity::oriel::CurrentCountdown(t) && t.kind==activity::Kind::Focus)
                activity::oriel::Open(t);else activity::oriel::StartCountdown(25*60,true);}
        } else if(y>=228 && y<295 && activity::oriel::openStash){
            ShowReferenceHome(false);activity::oriel::openStash();
        } else if(y>=304 && y<371){
            ShowReferenceHome(false);shell::Open(L"ms-settings:multitasking");
        } else if(y>=380 && y<447 && x>w/2 && openNotices){
            ShowReferenceHome(false);openNotices();
        } else if(y>=456 && y<569 && openCalendar){
            ShowReferenceHome(false);openCalendar();
        }
        return true;
    }
    default:return false;
    }
}
} // namespace otb