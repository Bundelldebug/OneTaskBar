#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <map>
#include <shellapi.h>

// A maximized custom-chrome HWND can expose the invisible resize frame as CLIENT
// pixels (WM_NCCALCSIZE), putting the actual page under a reserved edge. Compare
// mapped client pixels, not the padded GetWindowRect; leave normal frames alone.
namespace otb::custom::maxarea {
// Shell-negotiated ownership, not the monitor selected in Settings. Some hosts are
// component-only, some auto-hide, and a second physical monitor can have its own dock.
struct Band {HMONITOR monitor; UINT edge; RECT negotiated;};
inline std::map<HWND,Band> held;
inline void Released(HWND owner){held.erase(owner);}
inline void Approved(HWND owner,HMONITOR monitor,UINT edge,RECT band){
    if(monitor&&(edge==ABE_TOP||edge==ABE_BOTTOM)&&!IsRectEmpty(&band))held[owner]={monitor,edge,band};
    else Released(owner);
}
inline bool Scope(HMONITOR monitor,MONITORINFO& info){
    LONG top=info.rcMonitor.top,bottom=info.rcMonitor.bottom;
    for(const auto& entry:held){
        const auto& b=entry.second;if(b.monitor!=monitor)continue;
        if(b.edge==ABE_TOP)top=std::max(top,b.negotiated.bottom);
        if(b.edge==ABE_BOTTOM)bottom=std::min(bottom,b.negotiated.top);
    }
    // Never manufacture a reservation on an edge the user chose to overlap.
    info.rcWork.top=top>info.rcMonitor.top?std::max(top,info.rcWork.top):info.rcMonitor.top;
    info.rcWork.bottom=bottom<info.rcMonitor.bottom?std::min(bottom,info.rcWork.bottom):info.rcMonitor.bottom;
    return (top>info.rcMonitor.top||bottom<info.rcMonitor.bottom)&&!IsRectEmpty(&info.rcWork);
}
struct Attempt {
    HWND window=nullptr;
    DWORD process=0;
    HMONITOR monitor=nullptr;
    RECT work{};
    void Observe(HWND foreground,bool maximized) {
        if(foreground!=window || !maximized)window=nullptr;
    }
    bool Claim(HWND next,DWORD pid,HMONITOR screen,const RECT& area) {
        if(window==next && process==pid && monitor==screen && EqualRect(&work,&area))return false;
        window=next;process=pid;monitor=screen;work=area;
        return true;
    }
};
struct View {RECT monitor{}, work{}, outer{}, client{}, visible{}; bool hasFrame=false; LONG_PTR style=0;};
inline bool Plan(const View& v, RECT& next) {
    const RECT &m=v.monitor,&w=v.work,&c=v.client,&o=v.outer;
    if (!(v.style&WS_MAXIMIZE) || IsRectEmpty(&w)||IsRectEmpty(&c)||IsRectEmpty(&o)) return false;
    // A borderless fullscreen player/F11 can retain WS_MAXIMIZE. A real fullscreen
    // visible frame is never a substitute for a maximized client in the work area.
    const auto covers=[&](const RECT& r){return r.left<=m.left+1&&r.top<=m.top+1&&r.right>=m.right-1&&r.bottom>=m.bottom-1;};
    if (covers(v.hasFrame?v.visible:o) && covers(c)) return false;
    const LONG top=w.top>m.top?std::max(0L,w.top-c.top):0;
    const LONG bottom=w.bottom<m.bottom?std::max(0L,c.bottom-w.bottom):0;
    if(!top&&!bottom)return false;
    next=o;next.top+=top;next.bottom-=bottom;
    return next.bottom>next.top;
}
inline bool Read(HWND h,const MONITORINFO& info,View& v) {
    if (!IsWindowVisible(h)||IsIconic(h)||!IsZoomed(h)||GetAncestor(h,GA_ROOT)!=h||
        (GetWindowLongPtrW(h,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE)))return false;
    DWORD cloaked=0;
    if(SUCCEEDED(DwmGetWindowAttribute(h,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&cloaked)return false;
    v.monitor=info.rcMonitor;v.work=info.rcWork;v.style=GetWindowLongPtrW(h,GWL_STYLE);
    if(!GetWindowRect(h,&v.outer)||!GetClientRect(h,&v.client))return false;
    POINT tl{v.client.left,v.client.top},br{v.client.right,v.client.bottom};
    if(!ClientToScreen(h,&tl)||!ClientToScreen(h,&br))return false;
    v.client={tl.x,tl.y,br.x,br.y};
    v.hasFrame=SUCCEEDED(DwmGetWindowAttribute(h,DWMWA_EXTENDED_FRAME_BOUNDS,&v.visible,sizeof(v.visible)));
    return true;
}
inline bool Position(HWND h,const RECT& next){
    return SetWindowPos(h,nullptr,next.left,next.top,next.right-next.left,next.bottom-next.top,
        SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_ASYNCWINDOWPOS)!=FALSE;
}
}
