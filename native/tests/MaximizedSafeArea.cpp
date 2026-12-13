// Standalone: changes only process-owned HWNDs. No shell reservations, user apps or input.
#include <optional>
#include "custom/MaximizedArea.h"
#include <cstdio>
namespace ma=otb::custom::maxarea;
static bool good=true;
static void Check(bool v,const char* label){std::printf("%s %s\n",v?"PASS":"FAIL",label);good&=v;}
static LRESULT CALLBACK Frame(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_NCCALCSIZE)return 0; // Chromium-like full-client frame without native insets
    if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    return DefWindowProcW(h,m,w,l);
}
static void CheckClientBounds() {
    for(const LONG x:{-2560L,0L,1920L})for(const LONG band:{26L,48L,72L,96L}){
        ma::View v;v.monitor={x,-720,x+1920,360};v.work={x,-720+band,x+1920,360-band};v.style=WS_OVERLAPPEDWINDOW|WS_MAXIMIZE;
        v.outer={x-8,v.work.top-8,x+1928,v.work.bottom+8};v.client=v.outer;v.visible=v.work;v.hasFrame=true;RECT dest{};
        Check(ma::Plan(v,dest)&&dest.top==v.work.top&&dest.bottom==v.work.bottom&&dest.left==v.outer.left,"custom client corrected on both reserved edges without changing width");
        v.client=v.work;Check(!ma::Plan(v,dest),"normal DWM overscan with usable client already inside remains untouched");
        v.style=WS_VISIBLE|WS_POPUP|WS_MAXIMIZE;v.visible=v.monitor;v.client=v.monitor;
        Check(!ma::Plan(v,dest),"true borderless fullscreen retaining maximize is untouched");
        v.style=WS_OVERLAPPEDWINDOW|WS_MAXIMIZE;Check(!ma::Plan(v,dest),"fullscreen retaining its caption style and maximize bit is untouched");
        v.style=WS_OVERLAPPEDWINDOW;Check(!ma::Plan(v,dest),"normal / snapped window is untouched");
        v.style|=WS_MAXIMIZE;v.work=v.monitor;Check(!ma::Plan(v,dest),"no reserved edges means no correction");
    }
}

static std::optional<int> CheckOwnedWindow(HWND& window) {
    if(!window)return 3;
    // Offscreen; candidate geometry only, never modify the real monitor work area.
    SetWindowLongPtrW(window,GWL_STYLE,GetWindowLongPtrW(window,GWL_STYLE)|WS_MAXIMIZE);
    SetWindowPos(window,HWND_BOTTOM,-16000,-16000,800,650,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_FRAMECHANGED);
    DwmFlush();
    return std::nullopt;
}

int main(){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto one=reinterpret_cast<HMONITOR>(1),other=reinterpret_cast<HMONITOR>(2);
    const auto strip=reinterpret_cast<HWND>(3),dock=reinterpret_cast<HWND>(4);
    MONITORINFO seed{sizeof(MONITORINFO)};seed.rcMonitor={-1200,0,0,900};seed.rcWork={-1200,12,0,840};
    auto m=seed;Check(!ma::Scope(one,m),"unrelated shell work area alone is not owned");
    ma::Approved(strip,one,ABE_TOP,{-1200,0,0,48});m=seed;
    Check(ma::Scope(one,m)&&m.rcWork.top==48&&m.rcWork.bottom==900,"top registration honors 48px negotiation without inventing bottom margin");
    ma::Approved(dock,one,ABE_BOTTOM,{-1200,836,0,900});m=seed;
    Check(ma::Scope(one,m)&&m.rcWork.top==48&&m.rcWork.bottom==836,"both real registrations accepted independently");
    m=seed;Check(!ma::Scope(other,m),"other monitor untouched");
    ma::Attempt attempt;
    Check(attempt.Claim(strip,17,one,seed.rcWork),"first eligible maximize submits a correction");
    attempt.Observe(strip,true);
    Check(!attempt.Claim(strip,17,one,seed.rcWork),"asynchronously resistant client cannot submit the same correction forever");
    auto changed=seed.rcWork;changed.top+=5;
    Check(attempt.Claim(strip,17,one,changed),"changed work area permits a new correction");
    attempt.Observe(strip,false);
    Check(attempt.Claim(strip,17,one,changed),"restoring and maximizing again permits a new correction");
    ma::Released(strip);m=seed;Check(ma::Scope(one,m)&&m.rcWork.top==0&&m.rcWork.bottom==836,"released top edge untouched");
    ma::Released(dock);m=seed;Check(!ma::Scope(one,m),"auto-hide/behind-dock removal releases ownership");
    CheckClientBounds();
    WNDCLASSW wc{};wc.lpfnWndProc=Frame;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"OneTaskBar_OwnedSafeAreaProbe";
    if(!RegisterClassW(&wc))return 2;
    HWND fg=GetForegroundWindow();HWND h=CreateWindowW(wc.lpszClassName,L"One TaskBar owned edge probe",WS_OVERLAPPEDWINDOW,0,0,500,400,nullptr,nullptr,wc.hInstance,nullptr);
    if (auto outcome = CheckOwnedWindow(h)) return *outcome;
    RECT raw{};GetWindowRect(h,&raw);MONITORINFO simulated{sizeof(MONITORINFO)};simulated.rcMonitor={raw.left-10,raw.top-46,raw.right+10,raw.bottom+46};
    simulated.rcWork={raw.left,raw.top+8,raw.right,raw.bottom-8};
    ma::View view{};RECT next{};
    WINDOWPLACEMENT prior{sizeof(WINDOWPLACEMENT)},after{sizeof(WINDOWPLACEMENT)};GetWindowPlacement(h,&prior);
    Check(ma::Read(h,simulated,view)&&view.hasFrame&&ma::Plan(view,next),"owned full-client maximized HWND exposes live DWM and 8px overflow");
    Check(ma::Position(h,next),"own HWND positioned without focus or Z-order change");
    ma::View fitted{};Check(ma::Read(h,simulated,fitted)&&fitted.client.top==simulated.rcWork.top&&fitted.client.bottom==simulated.rcWork.bottom&&!ma::Plan(fitted,next),"client first and last rows now inside work area; second pass is a no-op");
    GetWindowPlacement(h,&after);Check(IsZoomed(h)&&EqualRect(&prior.rcNormalPosition,&after.rcNormalPosition),"maximize state and normal restoration rectangle retained");
    Check(GetForegroundWindow()==fg,"foreground not changed");
    DestroyWindow(h);UnregisterClassW(wc.lpszClassName,wc.hInstance);return good?0:1;
}
