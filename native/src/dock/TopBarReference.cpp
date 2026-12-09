#include "dock/TopBar.h"
#include "dock/CompanionAppearance.h"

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
constexpr float kTop = 8, kHeight = 34;
constexpr int kReferenceClock = 1;
constexpr UINT_PTR kHomeLeave = 83;

D2D1_COLOR_F PanelInk(float a = 1) { return companion_look::StripInk(a); }

void Round(ID2D1DeviceContext* c, D2D1_RECT_F r, float radius, D2D1_COLOR_F ink) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    Com<ID2D1SolidColorBrush> b;
    if (SUCCEEDED(c->CreateSolidColorBrush(ink,b.Put())))
        c->FillRoundedRectangle(D2D1::RoundedRect(r,radius,radius),b.Get());
}

void Label(ID2D1DeviceContext* c, const std::wstring& s, float size, D2D1_RECT_F r, float opacity = 1,
          Align alignment = Align::Leading, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_SEMI_BOLD) {
    if(r.right<=r.left || s.empty()) return;
    draw::Label(c,s,size,weight,alignment,r,companion_look::StripInk(opacity),false);
}

std::wstring Time(const SYSTEMTIME& now, bool suffix = false) {
    wchar_t result[64]{};
    GetTimeFormatEx(loc::Locale(),TIME_NOSECONDS,&now,nullptr,result,64);
    (void)suffix;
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

void Mark(ID2D1DeviceContext* c,const char* kind,float x,float y,float size,D2D1_COLOR_F color) {
    glyphs::Draw(c,kind,color,D2D1::Point2F(x,y),size);
}
}

void TopBar::LayoutReference(const RECT& monitor,const SYSTEMTIME& now) {
    const HMONITOR display=MonitorFromRect(&monitor,MONITOR_DEFAULTTOPRIMARY);
    for(auto* item:{left.get(),right.get(),glance.get()}) item->UseMonitorDpi(display);
    const float s=right->Scale();
    const float available=(monitor.right-monitor.left)/s;
    referenceCenter=(monitor.left+monitor.right)/2;
    referenceY=monitor.top+int(std::lround(kTop*s));
    referenceDay=Day(now,L"ddd");
    referenceTime=Time(now);
    WeatherReport weather;
    referenceWeather=Weather::Instance().Current(weather) ?
        std::to_wstring(int(std::lround(weather.temperature)))+L"°" : L"";
    const float status=24+draw::TextWidth(referenceTime,14,DWRITE_FONT_WEIGHT_SEMI_BOLD)+
        draw::TextWidth(referenceDay,13,DWRITE_FONT_WEIGHT_NORMAL)+8+
        (referenceWeather.empty()?0:10+draw::TextWidth(referenceWeather,13,DWRITE_FONT_WEIGHT_NORMAL))+
        (batteryLevel<0?0:44);
    const auto slots=companion_look::Arrange(available,status);
    referenceLimit=slots.home;
    referenceCompact=slots.compact;
    leftParts={{kReferenceClock,0,slots.status}};
    const auto place=[&](Surface& item,float x,float width){
        RECT desired{monitor.left+LONG(std::lround(x*s)),referenceY,0,referenceY+LONG(std::lround(kHeight*s))},old{};
        desired.right=desired.left+LONG(std::lround(width*s));
        if(!GetWindowRect(item.Handle(),&old) || !EqualRect(&old,&desired))
            item.Place(desired.left,desired.top,desired.right-desired.left,desired.bottom-desired.top);
    };
    const auto physical=[&](float x){return monitor.left+LONG(std::lround(x*s));};
    const auto band=[&](float x,float end) {
        return RECT{physical(x),referenceY,physical(end),referenceY+LONG(std::lround(kHeight*s))};
    };
    referenceLeftBase=band(slots.clockX,slots.clockX+slots.status);
    referenceRightBase=band(slots.quickX,slots.quickX+std::max(1.f,slots.quickWidth));
    if(!HomeInMotion()) referenceShift=0;
    place(*left,slots.clockX-referenceShift/s,slots.status);
    left->SetInputArea({0,0,slots.status,kHeight},kHeight/2);
    referenceShowQuick=slots.quickWidth>0;
    parts.clear();
    if(referenceShowQuick) parts={{5,0,36},{7,36,36}};
    place(*right,slots.quickX+referenceShift/s,std::max(1.f,slots.quickWidth));
    right->SetInputArea({0,0,slots.quickWidth,kHeight},kHeight/2);
    referenceWidgetLane=band(slots.leftBegin,slots.leftEnd);
    referenceWorldLane=band(slots.rightBegin,slots.rightEnd);
    DrawReferenceStatus();
    LayoutGlance(monitor);
    DrawReferenceRight();
}

void TopBar::DrawReferenceStatus() {
    if(concealed || leftParts.empty()) return;
    const float width=leftParts.front().width;
    left->Draw([&](ID2D1DeviceContext* c){
        const float mid=kHeight/2;
        companion_look::Strip(c,{0,0,width,kHeight},mid,hover==kReferenceClock);
        float x=12;
        const auto text=[&](const std::wstring& value,float size,DWRITE_FONT_WEIGHT weight,float opacity){
            const float length=draw::TextWidth(value,size,weight);
            if(x+length>width-8)return false;
            draw::Label(c,value,size,weight,Align::Leading,{x,0,x+length+1,kHeight},companion_look::StripInk(opacity),false);
            x+=length+8;
            return true;
        };
        // The time is never elided in favor of a secondary metric.
        text(referenceTime,14,DWRITE_FONT_WEIGHT_SEMI_BOLD,1);
        text(referenceDay,13,DWRITE_FONT_WEIGHT_NORMAL,.78f);
        if(!referenceWeather.empty()) text(referenceWeather,13,DWRITE_FONT_WEIGHT_NORMAL,.78f);
        if(batteryLevel>=0 && x+34<=width-6)
            DrawBatteryPill(c,{x,mid-7.5f,x+34,mid+7.5f},batteryLevel,batteryConnected);
    });
}

void TopBar::ReloadReferenceOptions() {
    // Widget ownership, per-side placement and the world zone are read by the widget settings owner.
}
void TopBar::DrawReferenceRight() {
    if(concealed || !referenceShowQuick) return;
    right->Draw([&](ID2D1DeviceContext* c){
        constexpr float mid=kHeight/2;
        companion_look::Strip(c,{0,0,72,kHeight},mid);
        if(hover==5 || hover==7) {
            const float x=hover==5?2.f:36.f;
            Round(c,{x,2,x+34,kHeight-2},15,companion_look::StripInk(.1f));
        }
        Mark(c,"notification",18,mid,17,companion_look::StripInk(hover==5?1.f:.85f));
        if(!noticeIcons.empty()) Round(c,{24,8,29,13},2.5f,companion_look::StripInk());
        Mark(c,muted?"mute":"volume",54,mid,17,companion_look::StripInk(hover==7?1.f:.85f));
    });
}

bool TopBar::CompanionWorldLane(RECT& lane) const {
    if(!style::companionBar || concealed || IsRectEmpty(&referenceWorldLane))return false;
    lane=referenceWorldLane;
    return right && right->Visible() && lane.right-lane.left>=int(std::ceil(40*right->Scale()));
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
    referenceShift=shift;
}

bool TopBar::HomeInMotion()const {return referenceHome.goal>0 || referenceHome.moving;}

void TopBar::ShowReferenceHome(bool open) {
    if(!style::companionBar || concealed) return;
    if(referenceHome.goal==(open?1.:0.) && (referenceHome.moving || referenceHome.value==referenceHome.goal))return;
    if(open){
        if(!referenceHome.moving) referenceCompactHovered=glanceHover;
        if(drop && drop->Visible())drop->HideNow();
        HideActivities();
        referenceStash=activity::oriel::Stash().size();
        referenceHasMedia=media.active;
        referencePressed=false;
        SetTimer(glance->Handle(),kHomeLeave,65,nullptr);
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
    const float w=referenceLimit;
    const companion_look::HomeFace face(w,referenceHasMedia,referenceStash!=0);
    const float h=face.height;
    referenceHeight=h;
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
    glance->SetInputArea(shape,corner);
    referenceHomeBounds={x+LONG(std::floor(shape.left*s)),referenceY,x+LONG(std::ceil(shape.right*s)),referenceY+LONG(std::ceil(height*s))};
    if(!glance->Visible())glance->Show();
    glance->Draw([&](ID2D1DeviceContext* c){
        const float compactInk=companion_motion::CompactInk(float(referenceHome.value),ink);
        companion_look::Strip(c,shape,corner,referenceCompactHovered?compactInk:0.f);
        if(compactInk>.001f && !glanceRows.empty()){
            // Carry the actual outgoing glyph, title and cover through the seam on the same HWND.
            const auto& row=glanceRows[companion::Find(glanceRows,glanceKey)];
            D2D1_MATRIX_3X2_F saved;c->GetTransform(&saved);
            const float design=glanceDrawWidth>0?glanceDrawWidth:compact;
            c->SetTransform(D2D1::Matrix3x2F::Scale(compact/design,1)*
                D2D1::Matrix3x2F::Translation(cx-compact*.5f,0)*saved);
            PaintGlanceFace(c,row,GlanceCaption(row),design,compactInk*(.4f+.6f*glanceAmount));
            c->SetTransform(saved);
        }
        if(ink<.005f)return;
        c->PushAxisAlignedClip({shape.left+8,0,shape.right-8,shape.bottom-7},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        // Design coordinates stay fixed during the spring. Clip reveals them instead of stretching type and album art.
        const float left=cx-w/2+18,right=cx+w/2-18,mid=(left+right)/2;
        SYSTEMTIME now{};GetLocalTime(&now);
        const auto date=loc::Date(now,face.stacked?L"M월 d일":L"M월 d일 dddd");
        Label(c,date,face.stacked?18:21,{left,13,right-(face.stacked?29:117),54},ink,Align::Leading,DWRITE_FONT_WEIGHT_BOLD);
        if(!face.stacked)
            Label(c,Time(now,true),14,{right-113,13,right-29,54},.75f*ink,Align::Trailing,DWRITE_FONT_WEIGHT_NORMAL);
        Round(c,{right-24,21,right+2,47},13,material::Wash(.08f*ink));
        Mark(c,"close",right-11,34,12,PanelInk(.78f*ink));
        if(referenceHasMedia){
            const float artSize=face.stacked?40.f:62.f,mediaTop=69;
            const auto art=D2D1::RectF(left,mediaTop,left+artSize,mediaTop+artSize);
            if(media.cover && glanceArtSource.Get()!=media.cover.Get()) {
                glanceArt.Reset();
                glanceArtSource=media.cover;
                c->CreateBitmapFromWicBitmap(media.cover.Get(),nullptr,glanceArt.Put());
            }
            if(glanceArt && media.cover && glanceArtSource.Get()==media.cover.Get()){
                const bool fade=ink<.995f;
                if(fade){
                    auto params=D2D1::LayerParameters1(art);
                    params.opacity=ink;
                    c->PushLayer(params,nullptr);
                }
                draw::Cover(c,glanceArt.Get(),art,face.stacked?9.f:12.f);
                if(fade)c->PopLayer();
            }else{
                Round(c,art,face.stacked?9:12,material::Wash(.09f*ink));
                Mark(c,"headphones",left+artSize/2,mediaTop+artSize/2,artSize*.4f,PanelInk(.66f*ink));
            }
            const float textX=left+artSize+(face.stacked?8:14),textEnd=face.stacked?right:right-116;
            Label(c,media.title,face.stacked?14:16,{textX,mediaTop,textEnd,mediaTop+23},ink);
            Label(c,media.artist,face.stacked?12:13,{textX,mediaTop+21,textEnd,mediaTop+43},
                .73f*ink,Align::Leading,DWRITE_FONT_WEIGHT_NORMAL);
            const float cy=face.MediaY(),designLeft=cx-w/2;
            for(int i=0;i<3;++i){
                const bool active=i==0?media.canPrevious:i==1?media.canPlay:media.canNext;
                const float glyphX=designLeft+face.MediaX(i);
                if(i==1) Round(c,{glyphX-16,cy-16,glyphX+16,cy+16},16,material::Wash(.12f*ink));
                Mark(c,i==0?"previous":i==1?(media.playing?"pause":"play"):"next",glyphX,cy,
                    i==1?18:15,PanelInk((active?1.f:.28f)*ink));
            }
            if(media.duration>0){
                const float start=face.stacked?left:textX,end=face.stacked?right:right-120,y=face.stacked?119.f:mediaTop+53;
                Round(c,{start,y,end,y+4},2,material::Wash(.16f*ink));
                Round(c,{start,y,start+(end-start)*float(std::clamp(media.Current()/media.duration,0.,1.)),y+4},2,PanelInk(.81f*ink));
            }
        }
        const float controls=face.controls;
        // One grouped action well, not a collection of duplicate rounded cards.
        const float wellEnd=face.controls+face.actions+(referenceStash?54.f:0.f);
        material::Card(c,{left,controls,right,wellEnd},19,ink);
        if(face.stacked) Round(c,{left+12,controls+61,right-12,controls+62},.5f,material::Wash(.11f*ink));
        else Round(c,{mid-.5f,controls+14,mid+.5f,controls+48},.5f,material::Wash(.11f*ink));
        auto action=[&](float x,float end,float y,const char* icon,const std::wstring& title,const std::wstring& detail){
            Mark(c,icon,x+22,y+29,19,PanelInk(.91f*ink));
            Label(c,title,15,{x+42,y+6,end-6,y+34},ink,Align::Leading,DWRITE_FONT_WEIGHT_SEMI_BOLD);
            Label(c,detail,12,{x+42,y+31,end-6,y+55},.72f*ink,Align::Leading,DWRITE_FONT_WEIGHT_NORMAL);
        };
        activity::Item timer;
        const bool countdown=activity::oriel::CurrentCountdown(timer);
        action(left,face.stacked?right:mid-4,controls,"timer",Name(L"타이머",L"Timer",L"タイマー",L"计时器"),
            countdown&&timer.kind!=activity::Kind::Focus ? activity::Text(timer) : Name(L"시계 열기",L"Open Clock",L"時計を開く",L"打开时钟"));
        action(face.stacked?left:mid+4,right,controls+(face.stacked?62.f:0.f),"focus",Name(L"집중",L"Focus",L"集中",L"专注"),
            countdown&&timer.kind==activity::Kind::Focus ? activity::Text(timer) : Name(L"25분 시작",L"Start 25 min",L"25分を開始",L"开始 25 分钟"));
        if(referenceStash){
            const float y=face.StashY();
            Round(c,{left+14,y-4,right-14,y-3},.5f,material::Wash(.11f*ink));
            Mark(c,"folder",left+22,y+23,17,PanelInk(.82f*ink));
            Label(c,Name(L"보관함",L"Stash",L"保管庫",L"暂存"),14,{left+35,y,right-75,y+46},.94f*ink);
            Label(c,std::to_wstring(referenceStash),13,{right-58,y,right-13,y+46},.64f*ink,Align::Trailing);
        }
        c->PopAxisAlignedClip();
    });
}

void TopBar::ResetReferenceInteraction(){
    FrameClock::Instance().Stop(&referenceHome);
    FrameClock::Instance().Stop(&glanceAmount);
    KillTimer(glance->Handle(),kHomeLeave);
    glancePreview=glanceHover=referencePressed=false;
    referenceHome.Rest(0);glanceAmount=1;glanceAccent.Kick(false);
    referenceShift=0;glanceAway=0;glanceReturnAt=0;
}
void TopBar::DismissReferenceHome(bool escape,bool clicked,POINT pointer) {
    if(referenceHome.goal>0 && (escape || (clicked && !glance->ElasticContains(pointer))))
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
    if(m==WM_LBUTTONUP && referenceHome.moving && referenceHome.goal==0){
        const RECT tap=CompanionSlotBounds();
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(glance->Handle(),&p);
        if(PtInRect(&tap,p))ShowReferenceHome(true);
        return true; // No old button can fire while its card retracts.
    }
    switch(m){
    case WM_MOUSEACTIVATE:r=MA_NOACTIVATE;return true;
    case WM_MOUSEMOVE:case WM_MOUSELEAVE:return true;
    case WM_KEYDOWN:if(w==VK_ESCAPE){ShowReferenceHome(false);return true;}return false;
    case WM_RBUTTONUP:ShowReferenceHome(referenceHome.goal==0);return true;
    case WM_LBUTTONUP:{
        if(referenceHome.Ink()<.8)return true;
        const float s=glance->Scale(),x=GET_X_LPARAM(l)/s-14,y=GET_Y_LPARAM(l)/s,w=referenceLimit;
        const companion_look::HomeFace face(w,referenceHasMedia,referenceStash!=0);
        if(y<63){
            if(x>w-56 && y>=13 && y<=54) ShowReferenceHome(false);
            return true;
        }
        const int transport=face.HitMedia(x,y);
        if(transport>=0 && !probe){
            if(transport==0 && media.canPrevious)session->Previous();
            else if(transport==1 && media.canPlay)session->PlayPause();
            else if(transport==2 && media.canNext)session->Next();
            return true;
        }
        const int action=face.HitAction(x,y);
        if(action>=0){
            if(action==0){ShowReferenceHome(false);activity::OpenClock();}
            else {
                activity::Item timer;
                if(activity::oriel::CurrentCountdown(timer) && timer.kind==activity::Kind::Focus)
                    activity::oriel::Open(timer);
                else activity::oriel::StartCountdown(25*60,true);
                DrawReferenceHome();
            }
        } else if(referenceStash && y>=face.StashY() && y<face.StashY()+46 && activity::oriel::openStash){
            ShowReferenceHome(false);activity::oriel::openStash();
        }
        return true;
    }
    default:return false;
    }
}} // namespace otb