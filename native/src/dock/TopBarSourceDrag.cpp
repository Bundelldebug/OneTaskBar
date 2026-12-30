#include "dock/TopBar.h"
#include "ui/Style.h"
#include <cmath>
#include <windowsx.h>

namespace otb {
void TopBar::CancelSourceDrag(){
    const HWND capture=sourcePressWindow;
    sourcePressWindow=nullptr;sourcePressKey.clear();sourceDropKey.clear();sourceDragging=false;
    if(sourceGhost&&sourceGhost->Visible())sourceGhost->Hide();
    if(capture&&GetCapture()==capture)ReleaseCapture();
}
bool TopBar::MoveDraggedSource(const std::wstring& key, UINT& msg, LRESULT& result, bool& main, POINT& at) {
    std::wstring target;
    if(glance->ElasticContains(at))target=glanceKey;
    else for(const auto& s:satellites)if(s.face&&s.face->Visible()&&s.face->ElasticContains(at)){target=s.key;break;}
    if(msg==WM_MOUSEMOVE){
        if(sourceGhost&&sourceGhost->Visible()){
            const int d=sourceGhost->PixelWidth();
            SetWindowPos(sourceGhost->Handle(),HWND_TOPMOST,at.x-d/2,at.y-d/2,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
        }
        if(sourceDropKey!=target){sourceDropKey=target;DrawGlance();}
        result=0;return true;
    }
    const bool dragged=sourceDragging;
    const bool tapSatellite=!main&&!dragged&&key==sourcePressKey&&target==key;
    const auto source=sourcePressKey;
    const int armed=compactDownKey;
    CancelSourceDrag();
    if(main&&!dragged)compactDownKey=armed; // native capture cancellation clears its press bookkeeping
    if((dragged||tapSatellite)&&sourceOrder.Swap(source,tapSatellite?glanceKey:target)){
        ArrangeSources();DrawGlance();
    }else if(dragged)DrawGlance();
    return dragged||!main;
}

void TopBar::HitTestSource(HWND& hwnd, POINT& at) {
    // Satellite client messages, like the primary compact face, arrive in 32 DIP
    // design coordinates even while the real round footprint is growing.
    auto slot=std::find_if(satellites.begin(),satellites.end(),[&](const auto& s){return s.face&&s.face->Handle()==hwnd;});
    if(slot!=satellites.end()&&!IsRectEmpty(&slot->rect)){
        const auto& r=slot->rect;
        float basis=32.f*slot->face->Scale();
        at={r.left+LONG(std::lround(at.x*(r.right-r.left)/basis)),r.top+LONG(std::lround(at.y*(r.bottom-r.top)/basis))};
    }else ClientToScreen(hwnd,&at);
}

bool TopBar::StopSourceDrag(HWND& hwnd, UINT& msg, bool& main) {
    if(msg==WM_CANCELMODE||msg==WM_CAPTURECHANGED){
        if(sourcePressWindow==hwnd){CancelSourceDrag();if(!main)DrawGlance();}
        return true;
    }
    if(msg!=WM_LBUTTONDOWN&&msg!=WM_LBUTTONUP&&msg!=WM_MOUSEMOVE)return true;
    if(HomeInMotion()||concealed||!style::companionBar)return true;
    return false;
}

bool TopBar::SourcePointer(HWND hwnd,const std::wstring& key,UINT msg,LPARAM l,LRESULT& r,bool main){
    if (StopSourceDrag(hwnd, msg, main)) return false;
    if(!inlineNotice.live.empty())return true;
    POINT at{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    const auto center=CompanionSlotBounds();
    if(main&&!IsRectEmpty(&center)&&glanceDrawWidth>0){
        // Surface::Procedure already inverse-mapped the elastic HWND to design pixels.
        at.x=center.left+LONG(std::lround(at.x*(center.right-center.left)/(glanceDrawWidth*glance->Scale())));
        at.y+=center.top;
    }else if(!main){
        HitTestSource(hwnd, at);
    }else ClientToScreen(hwnd,&at);
    if(msg==WM_LBUTTONDOWN){
        if(key.empty()||key==L"@day"||sourceOrder.shown.size()<2)return false;
        sourcePressAt=at;sourcePressKey=key;sourcePressWindow=hwnd;sourceDragging=false;
        SetCapture(hwnd);
        return !main; // the ordinary transport still arms on a short main press.
    }
    if(sourcePressWindow!=hwnd)return false;
    if(GetCapture()!=hwnd){CancelSourceDrag();return !main;}
    if(msg==WM_MOUSEMOVE&&!sourceDragging){
        const LONG threshold=std::max(4L,LONG(std::ceil(6*glance->Scale())));
        if(std::abs(at.x-sourcePressAt.x)<threshold&&std::abs(at.y-sourcePressAt.y)<threshold)return !main;
        sourceDragging=true;
        compactDownKey=0;
        CancelCompanionHover(glance->Handle());
        KillTimer(glance->Handle(),kGlanceRest);
        const auto* row=FindSource(sourcePressKey);
        if(!row){CancelSourceDrag();return true;}
        if(!sourceGhost)sourceGhost=std::make_unique<Surface>(L"One TaskBar activity drag",true);
        sourceGhost->UseMonitorDpi(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST));
        const int d=std::max(1,int(std::lround(32*sourceGhost->Scale())));
        sourceGhost->Place(at.x-d/2,at.y-d/2,d,d);
        sourceGhost->Draw([&](ID2D1DeviceContext* c){SourceBadge(c,*row,32);});
        sourceGhost->SetPresentation(.88f,false);sourceGhost->Show();
    }
    return MoveDraggedSource(key, msg, r, main, at);
}
}
