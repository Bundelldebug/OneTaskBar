#include "dock/TopBar.h"
#include "core/Json.h"

#include "activity/OrielActivities.h"
#include "dock/BarWidgets.h"
#include "dock/MediaDrop.h"
#include "gfx/FrameClock.h"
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
constexpr float kTop = 8, kHeight = 34, kGap = 8, kHomeWidth = 396;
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
    return D2D1::ColorF(hovered ? 0x29292B : 0x121214,hovered ? .95f : .88f);
}

void Gradient(ID2D1DeviceContext* c,D2D1_RECT_F r,float corner) {
    D2D1_GRADIENT_STOP stops[] = {
        {0,D2D1::ColorF(0x242428,.99f)}, {.35f,D2D1::ColorF(0x202025,.99f)},
        {.64f,D2D1::ColorF(0x1D1D22,.99f)}, {1,D2D1::ColorF(0x18181C,.99f)}
    };
    Com<ID2D1GradientStopCollection> colors;
    Com<ID2D1LinearGradientBrush> brush;
    if(SUCCEEDED(c->CreateGradientStopCollection(stops,4,colors.Put())) &&
       SUCCEEDED(c->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties({r.left,r.top},{r.right,r.bottom}),colors.Get(),brush.Put())))
        c->FillRoundedRectangle(D2D1::RoundedRect(r,corner,corner),brush.Get());
}

void Mark(ID2D1DeviceContext* c,const char* kind,float x,float y,float size,D2D1_COLOR_F color) {
    glyphs::Draw(c,kind,color,D2D1::Point2F(x,y),size);
}
}

void TopBar::LayoutReference(const RECT& monitor,const SYSTEMTIME& now) {
    const HMONITOR display=MonitorFromRect(&monitor,MONITOR_DEFAULTTOPRIMARY);
    for(auto* item:{left.get(),right.get(),glance.get()}) item->UseMonitorDpi(display);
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
    const float quickAt=half+seam+kGap;
    const float rightBudget=std::max(0.f,available-outer-(half+safe+kGap));
    parts.clear();
    referenceWorld=!referenceZone.empty() ? BarWidgets::WorldCapsule(referenceZone) : L"";
    referenceShowQuick=rightBudget>=72;
    if(referenceShowQuick){
        parts={{5,0,36},{7,36,36}};
        float rightWidth=72;        if(!referenceWorld.empty()){
            const float worldWidth=43+draw::TextWidth(referenceWorld,14,DWRITE_FONT_WEIGHT_SEMI_BOLD);
            if(rightWidth+kGap+worldWidth<rightBudget){
                parts.push_back({8,rightWidth+kGap,worldWidth});
                rightWidth+=kGap+worldWidth;
            }else referenceWorld.clear();
        }
        place(*right,quickAt,rightWidth);
        right->SetInputArea(D2D1::RectF(0,0,rightWidth,kHeight));
    }else{
        place(*right,quickAt,1);
        right->SetInputArea(D2D1::RectF(0,0,0,0));
    }
    const int start=monitor.left+int(std::lround(outer*s));
    const int end=monitor.left+int(std::lround((leftAt-kGap)*s));
    referenceWidgetLane=RECT{start,referenceY,end,referenceY+LONG(std::lround(kHeight*s))};
    GetWindowRect(left->Handle(),&referenceLeftBase);
    GetWindowRect(right->Handle(),&referenceRightBase);
    if(!HomeInMotion())ShiftReferenceLanes(0);
    DrawReferenceStatus();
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

void TopBar::ReloadReferenceOptions() {
    if(!style::companionBar) return;
    const auto settings=Json::ReadFile(LegacyDataFolder()+L"\\settings.json");
    auto list=L","+settings["TopBarWidgets"].String(L"system,weather,world")+L",";
    list.erase(std::remove(list.begin(),list.end(),L' '),list.end());
    referenceZone=list.find(L",world,")!=std::wstring::npos?settings["BarWidgetZone"].String(L"UTC"):L"";
}
void TopBar::DrawReferenceRight() {
    if(concealed || !referenceShowQuick) return;
    right->Draw([&](ID2D1DeviceContext* c){
        constexpr float mid=kHeight/2;
        Round(c,{0,0,72,kHeight},mid,Film());
        if(hover==5 || hover==7){
            const float x=hover==5?1.f:36.f;
            Round(c,{x,1,x+35,kHeight-1},16,White(.095f));
        }
        Mark(c,"notification",18,mid,17,White(hover==5?1.f:.83f));
        if(!noticeIcons.empty())Round(c,{24,9,30,15},3,D2D1::ColorF(0xE58D78));
        Mark(c,muted?"mute":"volume",54,mid,17,White(hover==7?1.f:.83f));        if(!referenceWorld.empty()&&!parts.empty()&&parts.back().id==8){
            const auto& world=parts.back();
            Round(c,{world.left,0,world.left+world.width,kHeight},mid,Film(hover==8));
            Mark(c,"internet",world.left+17,mid,16,D2D1::ColorF(0x36A1FA));
            Label(c,referenceWorld,14,{world.left+31,0,world.left+world.width-10,kHeight},.92f);
        }
    });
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
    const int movement=shift-referenceShift;
    if(movement && slideCompanionWidgets)slideCompanionWidgets(-movement);
    referenceShift=shift;
}

bool TopBar::HomeInMotion()const {return referenceHome.goal>0 || referenceHome.moving;}

void TopBar::ShowReferenceHome(bool open) {
    if(!style::companionBar || concealed) return;
    if(open){
        if(drop && drop->Visible())drop->HideNow();
        HideActivities();
        referenceStash=activity::oriel::Stash().size();
        referenceHasMedia=media.active;
        referencePressed=false;
        SetTimer(glance->Handle(),kHomeLeave,65,nullptr);
    }    referenceHome.Target(open,style::Animations());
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
    const float w=referenceLimit;
    const float h=referenceHasMedia ? (referenceStash?309.f:255.f) : (referenceStash?212.f:158.f);
    referenceHeight=h;    const float hostW=w+28,hostH=h+58;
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
        Label(c,Day(now,L"MMM d, dddd"),20,{left,13,right-123,54},.94f*ink,Align::Leading,DWRITE_FONT_WEIGHT_BOLD);
        Label(c,Time(now,true),19,{right-120,13,right-24,54},.83f*ink,Align::Trailing,DWRITE_FONT_WEIGHT_SEMI_BOLD);
        Mark(c,"close",right-6,34,12,White(.67f*ink));
        if(referenceHasMedia){        const float mediaTop=75;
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
        }
        const float controls=referenceHasMedia?161.f:67.f;
        auto action=[&](float x,float end,float y,const char* icon,const std::wstring& title,const std::wstring& detail){
            Round(c,{x,y,end,y+62},13,White(.07f*ink));
            Mark(c,icon,x+19,y+21,15,White(.75f*ink));
            Label(c,title,15,{x+35,y+7,end-9,y+35},.96f*ink);
            Label(c,detail,12,{x+35,y+34,end-9,y+56},.64f*ink);
        };
        activity::Item timer;
        const bool countdown=activity::oriel::CurrentCountdown(timer);
        action(left,mid-4,controls,"timer",Name(L"타이머",L"Timer",L"タイマー",L"计时器"),
            countdown&&timer.kind!=activity::Kind::Focus ? activity::Text(timer) : Name(L"시계 열기",L"Open Clock",L"時計を開く",L"打开时钟"));
        action(mid+4,right,controls,"focus",Name(L"집중",L"Focus",L"集中",L"专注"),
            countdown&&timer.kind==activity::Kind::Focus ? activity::Text(timer) : Name(L"25분 시작",L"Start 25 min",L"25分を開始",L"开始 25 分钟"));
        if(referenceStash){
            const float y=controls+70;
            Round(c,{left,y,right,y+46},12,White(.07f*ink));
            Mark(c,"folder",left+20,y+23,15,White(.75f*ink));
            Label(c,Name(L"보관함",L"Stash",L"保管庫",L"暂存"),14,{left+35,y,right-75,y+46},.94f*ink);
            Label(c,std::to_wstring(referenceStash),13,{right-58,y,right-13,y+46},.64f*ink,Align::Trailing);
        }        c->PopAxisAlignedClip();
    });
}

void TopBar::DismissReferenceHome(bool escape,bool clicked,POINT pointer) {
    if(referenceHome.goal>0 && (escape || (clicked && !PtInRect(&referenceHomeBounds,pointer))))
        ShowReferenceHome(false);
}

bool TopBar::ReferenceHomeMessage(UINT m,WPARAM w,LPARAM l,LRESULT& r) {
    if(m==WM_TIMER && w==kHomeLeave){
        POINT at{};GetCursorPos(&at);
        const bool down=(GetAsyncKeyState(VK_LBUTTON)&0x8000) || (GetAsyncKeyState(VK_RBUTTON)&0x8000);
        DismissReferenceHome((GetAsyncKeyState(VK_ESCAPE)&0x8000)!=0,down&&!referencePressed,at);
        referencePressed=down;
        return true;
    }
    if(!HomeInMotion())return false;
    switch(m){
    case WM_MOUSEACTIVATE:r=MA_NOACTIVATE;return true;
    case WM_MOUSEMOVE:case WM_MOUSELEAVE:return true;
    case WM_RBUTTONUP:ShowReferenceHome(false);return true;
    case WM_LBUTTONUP:{
        if(referenceHome.Ink()<.8)return true;
        const float s=glance->Scale(),x=GET_X_LPARAM(l)/s-14,y=GET_Y_LPARAM(l)/s,w=referenceLimit;
        if(y<63){ShowReferenceHome(false);return true;}
        if(referenceHasMedia && y>=75 && y<137 && x>w-137 && !probe){
            if(x<w-96 && media.canPrevious)session->Previous();
            else if(x<w-54 && media.canPlay)session->PlayPause();
            else if(x>=w-54 && media.canNext)session->Next();
        }
        const float controls=referenceHasMedia?161.f:67.f;
        if(y>=controls && y<controls+62){
            if(x<w/2){ShowReferenceHome(false);activity::OpenClock();}
            else {
                activity::Item timer;
                if(activity::oriel::CurrentCountdown(timer) && timer.kind==activity::Kind::Focus)
                    activity::oriel::Open(timer);
                else activity::oriel::StartCountdown(25*60,true);
                DrawReferenceHome();
            }
        } else if(referenceStash && y>=controls+70 && y<controls+116 && activity::oriel::openStash){
            ShowReferenceHome(false);activity::oriel::openStash();
        }
        return true;
    }
    default:return false;
    }
}} // namespace otb