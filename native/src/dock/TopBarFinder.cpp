#include "dock/TopBar.h"
#include "gfx/FrameClock.h"
#include "ui/Readability.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include <algorithm>
#include <cmath>
#include <windowsx.h>

namespace otb {
RECT TopBar::UpperFinderBounds()const{
    if(!style::companionBar||concealed||!finderWing||!finderInteractive)return {};
    return !IsRectEmpty(&finderDrawn)||finderWing->Visible()?finderSlot:RECT{};
}
void TopBar::PaintFinderInk(ID2D1DeviceContext* c,D2D1_RECT_F box,float alpha,float scale)const{
    glyphs::Draw(c,"search",material::Text(alpha),
        {(box.left+box.right)*.5f,(box.top+box.bottom)*.5f},17.f*scale);
}
void TopBar::DrawFinderWing(bool repaintGlass){
    if(!finderWing)return;
    auto& w=*finderWing;const float h=w.PixelHeight()/w.Scale(),width=w.PixelWidth()/w.Scale();
    const D2D1_RECT_F box{0,0,width,h};
    if(repaintGlass){
        // Use Quick Settings' panel blur/gray from the compact glyph through the open panel;
        // custom dock tint and wallpaper ink belong only to the lower dock.
        w.SetDockGlass(false);w.SetBackdropBlur(-1);w.SetBackdropHidden(false);
        w.SetGlassShape(box,h*.5f);w.SetInputArea(box,h*.5f);
        const int level=readability::At(w.Handle(),w.Scale());
        w.DrawPlate([&](auto*c){material::GlassPlate(c,box,h*.5f,true,level);});
    }
    w.Draw([&](auto*c){PaintFinderInk(c,box,1.f,finderZoom.value>0?float(finderZoom.value):1.f);});
}
void TopBar::AnimateFinder(bool down,bool hot){
    finderDown=down;finderHot=hot;
    const float goal=down?.89f:hot?1.075f:1.f;
    if(finderZoom.value<=0)finderZoom.value=1;
    if(!style::Animations()){finderZoom.value=goal;DrawFinderWing(false);return;}
    finderZoom.Start(goal,.14,1);
    FrameClock::Instance().Run(&finderZoom,[this](double sec){
        if(!finderWing||!finderWing->Visible())return false;
        finderZoom.Step(companion_motion::UpperDelta(sec,style::Pace()));DrawFinderWing(false);
        return finderZoom.Moving();
    });
}
void TopBar::SetFinderPresence(float alpha,bool interactive){
    finderPresence=std::clamp(alpha,0.f,1.f);finderInteractive=interactive;
    if(finderWing&&IsRectEmpty(&finderDrawn))finderWing->SetPresentation(finderPresence,interactive);
}
void TopBar::ResetFinderWing(){
    const bool owned=!IsRectEmpty(&finderDrawn);finderDrawn={};finderSlot={};
    if(owned && retireUpperFinder)retireUpperFinder();
    FrameClock::Instance().Stop(&finderZoom);finderZoom={};finderDown=finderHot=false;
    if(finderWing){
        if(GetCapture()==finderWing->Handle())ReleaseCapture();
        if(finderWing->Visible())finderWing->Hide();
    }
}
void TopBar::ReflowFromFinder(const RECT& drawn){
    if(EqualRect(&drawn,&finderDrawn))return;
    finderDrawn=drawn;UpdateCompanionOffsets();
}
void TopBar::ReserveFinder(RECT& center,const RECT& monitor,LONG gap,LONG gutter){
    // Keep its exact pressed rectangle throughout the round trip, even if Home
    // changes while a search result/timer is being activated.
    if(!IsRectEmpty(&finderDrawn)){
        if(finderWing&&finderWing->Visible())finderWing->Hide();
        center.left=std::min(center.left,finderDrawn.left);return;
    }
    const LONG size=referenceLeftBase.bottom-referenceY;
    if(size<=0)return;
    LONG x=center.left-gap-size;
    // An expanded calendar, clipboard or movable widget can cross this side.
    // Remain immediately left of the first obstructing footprint rather than stealing its input.
    RECT blocks[]={externalFootprint,studioFootprints[0],studioFootprints[1],FixedObstacle()};
    std::sort(std::begin(blocks),std::end(blocks),[](const RECT&a,const RECT&b){return a.left>b.left;});
    for(const auto& b:blocks)if(!IsRectEmpty(&b)&&b.top<referenceLeftBase.bottom&&b.bottom>referenceY&&
        x<b.right+gap&&x+size>b.left-gap)x=b.left-gap-size;
    if(x<monitor.left+gutter){finderSlot={};if(finderWing&&finderWing->Visible())finderWing->Hide();return;}
    const RECT next{x,referenceY,x+size,referenceY+size};finderSlot=next;
    if(!finderWing){
        finderWing=std::make_unique<Surface>(L"One TaskBar upper Finder",false,true);
        finderWing->OnMessage([this](UINT m,WPARAM,LPARAM lp,LRESULT& r){
            auto& w=*finderWing;
            switch(m){
            case WM_MOUSEACTIVATE:r=MA_NOACTIVATE;return true;
            case WM_MOUSEMOVE:if(!finderHot){
                TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,w.Handle(),0};TrackMouseEvent(&t);
                AnimateFinder(finderDown,true);}return true;
            case WM_MOUSELEAVE:if(finderHot)AnimateFinder(finderDown,false);return true;
            case WM_LBUTTONDOWN:SetCapture(w.Handle());AnimateFinder(true,true);return true;
            case WM_LBUTTONUP:{
                const bool down=finderDown;POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ClientToScreen(w.Handle(),&p);
                const RECT source=UpperFinderBounds();const bool hit=PtInRect(&source,p)&&w.ElasticContains(p);
                AnimateFinder(false,hit);if(GetCapture()==w.Handle())ReleaseCapture();
                if(down&&hit&&openUpperFinder){
                    if(beforeCompanionOpen)beforeCompanionOpen(CompanionPanel::Finder);
                    openUpperFinder(source);
                }return true;
            }
            case WM_CANCELMODE:case WM_CAPTURECHANGED:if(finderDown)AnimateFinder(false,false);return false;
            default:return false;}
        });
    }
    auto& w=*finderWing;RECT old{};GetWindowRect(w.Handle(),&old);
    w.UseMonitorDpi(MonitorFromRect(&monitor,MONITOR_DEFAULTTONEAREST));
    if(old.right-old.left!=size||old.bottom-old.top!=size||!w.Visible()){
        w.Place(x,next.top,size,size);DrawFinderWing();w.SetPresentation(finderPresence,finderInteractive);if(!w.Visible())w.Show();
    }else if(!EqualRect(&old,&next)){
        SetWindowPos(w.Handle(),nullptr,x,next.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    center.left=x;
}
} // namespace otb
