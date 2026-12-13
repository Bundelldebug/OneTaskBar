#include "dock/TopBar.h"
#include "launcher/LauncherPanel.h"
#include "ui/DockLook.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include "ui/Glyphs.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <windowsx.h>

namespace otb {
namespace {
constexpr int keys[]{5,7,TopBar::kCompanionClipboard};
void Combine(RECT& all,const RECT& part){
    if(!IsRectEmpty(&part)){RECT merged{};UnionRect(&merged,&all,&part);all=merged;}
}
}
void TopBar::PaintFixedInk(ID2D1DeviceContext* c,int id,D2D1_RECT_F box,float alpha,bool hot)const {
    const float x=(box.left+box.right)*.5f,y=box.top+std::min(34.f,box.bottom-box.top)*.5f;
    const char* glyph=id==5?"notification":id==7?(muted?"mute":"volume"):"clipboard";
    glyphs::Draw(c,glyph,CompactDockInk(1,alpha*(hot?1.f:.85f)),{x,y},17);
    if(id==5&&!noticeIcons.empty()){
        Com<ID2D1SolidColorBrush> b;
        if(SUCCEEDED(c->CreateSolidColorBrush(CompactDockInk(1,alpha),b.Put())))
            c->FillEllipse({{x+8.5f,y-6.5f},2.5f,2.5f},b.Get());
    }
}
void TopBar::DrawFixedWing(size_t i) {
    auto& w=*fixedWings[i];float scale=w.Scale();
    const float h=w.PixelHeight()/scale,width=w.PixelWidth()/scale;
    const D2D1_RECT_F box{0,0,width,h};dock_look::ConfigureBackdrop(w);
    w.SetGlassShape(box,h*.5f);
    w.SetInputArea(box,h*.5f);
    w.DrawPlate([&](auto* c){material::DockPlate(c,box,h*.5f);});
    w.Draw([&](auto* c){PaintFixedInk(c,keys[i],box,1,hover==keys[i]);});
}
bool TopBar::FixedWingMessage(size_t i,UINT message,WPARAM wp,LPARAM lp,LRESULT& r) {
    if(!fixedWings[i])return false;
    auto& w=*fixedWings[i];const int id=keys[i];
    switch(message){
    case WM_MOUSEACTIVATE:r=MA_NOACTIVATE;return true;
    case WM_MOUSEMOVE:{
        TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,w.Handle(),0};TrackMouseEvent(&t);
        if(hover!=id){hover=id;DrawFixedWing(i);}
        ArmCompanionHover(w.Handle(),id);return true;
    }
    case WM_MOUSELEAVE:CancelCompanionHover(w.Handle());if(hover==id){hover=0;DrawFixedWing(i);}return true;
    case WM_TIMER:if(wp==kCompanionHoverTimer)return InvokeCompanionHover(w.Handle());return false;
    case WM_LBUTTONDOWN:CancelCompanionHover(w.Handle());fixedPressed=id;SetCapture(w.Handle());return true;
    case WM_LBUTTONUP:{
        const bool pressed=fixedPressed==id;fixedPressed=0;
        if(GetCapture()==w.Handle())ReleaseCapture();
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ClientToScreen(w.Handle(),&p);
        if(pressed&&w.Visible()&&w.ElasticContains(p))Press(id);
        return true;
    }
    case WM_CAPTURECHANGED:if(fixedPressed==id)fixedPressed=0;return true;
    default:return false;
    }
}
RECT TopBar::FixedObstacle()const{
    RECT all{};
    for(const auto& [owner,face]:fixedFaces)Combine(all,face.drawn);
    for(const auto& w:fixedWings){RECT box{};if(w&&w->VisibleFootprint(box))Combine(all,box);}
    return all;
}
void TopBar::RetireFixedFaces(){
    while(!fixedFaces.empty()){
        auto i=fixedFaces.begin();auto* owner=i->first;fixedFaces.erase(i);
        owner->HideNow();
    }
    UpdateFixedWings();
}
void TopBar::ReflowFromFixed(LauncherPanel* owner,int id,const RECT& source,const RECT& drawn){
    if(!owner)return;
    if(IsRectEmpty(&drawn))fixedFaces.erase(owner);
    else{
        if(fixedFaces.empty())GetWindowRect(right->Handle(),&fixedGroupBase);
        fixedFaces[owner]={id,source,drawn};
    }
    UpdateFixedWings();
    UpdateCompanionOffsets();
}
void TopBar::UpdateWingWindow(MONITORINFO& mon, const HMONITOR& display, const int& height, auto& block, auto& borrowed,
    const LONG& room, const int& gap, auto& edge, auto& order) {
    for(int i:order){
        auto& w=fixedWings[i];
        const auto part=std::find_if(parts.begin(),parts.end(),[&](const auto& item){return item.id==keys[i];});
        if(borrowed[i]||part==parts.end()){
            if(w&&w->Visible()){CancelCompanionHover(w->Handle());w->Hide();}
            continue;
        }
        const LONG preferred=edge(part->left),width=std::clamp<LONG>(edge(part->left+part->width)-preferred,1,room);
        const LONG lo=mon.rcMonitor.left,hi=mon.rcMonitor.right-width;
        std::vector<LONG> candidates{preferred,lo,hi};
        for(const auto& b:block){candidates.push_back(b.left-width-gap);candidates.push_back(b.right+gap);}
        LONG best=std::clamp(preferred,lo,hi);long long bestCost=std::numeric_limits<long long>::max();
        for(LONG next:candidates){
            LONG x=std::clamp(next,lo,hi);
            long long penalty=0;
            for(const auto& b:block)penalty+=std::max(0L,std::min(x+width,b.right+gap)-std::max(x,b.left-gap));
            long long cost=penalty*100000+std::abs(long(x-preferred));
            for(const auto& [owner,f]:fixedFaces){
                if((keys[i]<f.id&&x>=f.drawn.right)||(keys[i]>f.id&&x+width<=f.drawn.left))cost+=room*2;
            }
            if(cost<bestCost){bestCost=cost;best=x;}
        }
        RECT next{best,fixedGroupBase.top,best+width,fixedGroupBase.bottom};block.push_back(next);
        if(!w){
            w=std::make_unique<Surface>(L"One TaskBar companion control",false,true);
            w->OnMessage([this,i](UINT m,WPARAM a,LPARAM b,LRESULT& r){return FixedWingMessage(i,m,a,b,r);});
        }
        RECT old{};GetWindowRect(w->Handle(),&old);
        if(!w->Visible()||old.right-old.left!=width||old.bottom-old.top!=height){
            w->UseMonitorDpi(display);w->Place(best,next.top,width,height);DrawFixedWing(i);if(!w->Visible())w->Show();
        }else if(!EqualRect(&old,&next))
            SetWindowPos(w->Handle(),nullptr,best,next.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
}

void TopBar::UpdateFixedWings(){
    if(!right)return;
    if(fixedFaces.empty()||concealed||!style::companionBar){
        if(!fixedSourceSuppressed)return;
        fixedSourceSuppressed=false;
        if(!concealed&&style::companionBar)DrawReferenceRight();
        right->SetPresentation(1,true);
        for(auto& w:fixedWings)if(w&&w->Visible()){CancelCompanionHover(w->Handle());w->Hide();}
        return;
    }
    MONITORINFO mon{sizeof(mon)};
    const auto display=MonitorFromWindow(right->Handle(),MONITOR_DEFAULTTONEAREST);
    if(!GetMonitorInfoW(display,&mon))return;
    fixedSourceSuppressed=true;
    right->SetPresentation(0,false);
    const int n=3,h=fixedGroupBase.bottom-fixedGroupBase.top;
    if(h<=0 || IsRectEmpty(&fixedGroupBase))return;
    std::vector<RECT> block;
    bool borrowed[n]{};
    for(const auto& [owner,f]:fixedFaces) {
        block.push_back(f.drawn);
        for(int i=0;i<n;i++)if(f.id==keys[i])borrowed[i]=true;
    }
    const LONG room=mon.rcMonitor.right-mon.rcMonitor.left;
    const int gap=MulDiv(4,GetDpiForWindow(right->Handle()),96);
    const float span=parts.empty()?0.f:parts.back().left+parts.back().width;
    const auto edge=[&](float dip){
        return fixedGroupBase.left+LONG(std::lround((fixedGroupBase.right-fixedGroupBase.left)*dip/std::max(1.f,span)));
    };
    // Preserve the order on either side of the replaced control. First pack the nearest
    // neighbor; the outer one is pushed by its neighbor instead of swapping places with it.
    int active=0;for(int i=0;i<n;i++)if(borrowed[i]){active=i;break;}
    std::array<int,3> order{0,1,2};
    std::stable_sort(order.begin(),order.end(),[&](int a,int b){return std::abs(a-active)<std::abs(b-active);});
    UpdateWingWindow(mon, display, h, block, borrowed, room, gap, edge, order);
}
} // namespace otb
