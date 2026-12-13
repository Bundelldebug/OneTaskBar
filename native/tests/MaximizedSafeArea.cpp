// Standalone: changes only process-owned HWNDs. No shell reservations, user apps or input.
#include <optional>
#include "custom/MaximizedArea.h"
#include <cstdio>
namespace ma=otb::custom::maxarea;
static bool good=true;
static void Check(bool passed, const char* label) {
    std::printf("%s %s\n", passed ? "PASS" : "FAIL", label);
    good &= passed;
}

static LRESULT CALLBACK Frame(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_NCCALCSIZE)return 0; // Chromium-like full-client frame without native insets
    if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    return DefWindowProcW(h,m,w,l);
}
static void CheckClientBounds() {
    for (const LONG x : {-2560L, 0L, 1920L}) {
        for (const LONG bandHeight : {26L, 48L, 72L, 96L}) {
            ma::View view;
            view.monitor={x,-720,x+1920,360};
            view.work={x,-720+bandHeight,x+1920,360-bandHeight};
            view.style=WS_OVERLAPPEDWINDOW|WS_MAXIMIZE;
            view.outer={x-8,view.work.top-8,x+1928,view.work.bottom+8};
            view.client=view.outer;
            view.visible=view.work;
            view.hasFrame=true;
            RECT destination{};
            Check(ma::Plan(view,destination)&&destination.top==view.work.top&&destination.bottom==view.work.bottom&&destination.left==view.outer.left,"custom client corrected on both reserved edges without changing width");
            view.client=view.work;
            Check(!ma::Plan(view,destination),"normal DWM overscan with usable client already inside remains untouched");
            view.style=WS_VISIBLE|WS_POPUP|WS_MAXIMIZE;
            view.visible=view.monitor;
            view.client=view.monitor;
            Check(!ma::Plan(view,destination),"true borderless fullscreen retaining maximize is untouched");
            view.style=WS_OVERLAPPEDWINDOW|WS_MAXIMIZE;
            Check(!ma::Plan(view,destination),"fullscreen retaining its caption style and maximize bit is untouched");
            view.style=WS_OVERLAPPEDWINDOW;
            Check(!ma::Plan(view,destination),"normal / snapped window is untouched");
            view.style|=WS_MAXIMIZE;
            view.work=view.monitor;
            Check(!ma::Plan(view,destination),"no reserved edges means no correction");
        }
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

static void CheckScopeAndAttempts() {
    const auto primary = reinterpret_cast<HMONITOR>(1),secondary=reinterpret_cast<HMONITOR>(2);
    const auto strip=reinterpret_cast<HWND>(3),dock=reinterpret_cast<HWND>(4);
    MONITORINFO seed{sizeof(MONITORINFO)};
    seed.rcMonitor={-1200,0,0,900};
    seed.rcWork={-1200,12,0,840};
    auto monitor = seed;
    Check(!ma::Scope(primary,monitor),"unrelated shell work area alone is not owned");
    ma::Approved(strip,primary,ABE_TOP,{-1200,0,0,48});
    monitor = seed;
    Check(ma::Scope(primary,monitor)&&monitor.rcWork.top==48&&monitor.rcWork.bottom==900,"top registration honors 48px negotiation without inventing bottom margin");
    ma::Approved(dock,primary,ABE_BOTTOM,{-1200,836,0,900});
    monitor = seed;
    Check(ma::Scope(primary,monitor)&&monitor.rcWork.top==48&&monitor.rcWork.bottom==836,"both real registrations accepted independently");
    monitor = seed;
    Check(!ma::Scope(secondary,monitor),"other monitor untouched");
    ma::Attempt attempt;
    Check(attempt.Claim(strip,17,primary,seed.rcWork),"first eligible maximize submits a correction");
    attempt.Observe(strip,true);
    Check(!attempt.Claim(strip,17,primary,seed.rcWork),"asynchronously resistant client cannot submit the same correction forever");
    auto changed=seed.rcWork;
    changed.top+=5;
    Check(attempt.Claim(strip,17,primary,changed),"changed work area permits a new correction");
    attempt.Observe(strip,false);
    Check(attempt.Claim(strip,17,primary,changed),"restoring and maximizing again permits a new correction");
    ma::Released(strip);
    monitor = seed;
    Check(ma::Scope(primary,monitor)&&monitor.rcWork.top==0&&monitor.rcWork.bottom==836,"released top edge untouched");
    ma::Released(dock);
    monitor = seed;
    Check(!ma::Scope(primary,monitor),"auto-hide/behind-dock removal releases ownership");
}

static int CheckWindowPlacement() {
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc=Frame;
    windowClass.hInstance=GetModuleHandleW(nullptr);
    windowClass.lpszClassName=L"OneTaskBar_OwnedSafeAreaProbe";
    if (!RegisterClassW(&windowClass))
        return 2;
    HWND foreground=GetForegroundWindow();
    HWND window=CreateWindowW(windowClass.lpszClassName,L"One TaskBar owned edge probe",WS_OVERLAPPEDWINDOW,0,0,500,400,nullptr,nullptr,windowClass.hInstance,nullptr);
    if (auto outcome = CheckOwnedWindow(window))
        return *outcome;
    RECT raw{};
    GetWindowRect(window,&raw);
    MONITORINFO simulated{sizeof(MONITORINFO)};
    simulated.rcMonitor={raw.left-10,raw.top-46,raw.right+10,raw.bottom+46};
    simulated.rcWork={raw.left,raw.top+8,raw.right,raw.bottom-8};
    ma::View view{};
    RECT next{};
    WINDOWPLACEMENT prior{sizeof(WINDOWPLACEMENT)},after{sizeof(WINDOWPLACEMENT)};
    GetWindowPlacement(window,&prior);
    Check(ma::Read(window,simulated,view)&&view.hasFrame&&ma::Plan(view,next),"owned full-client maximized HWND exposes live DWM and 8px overflow");
    Check(ma::Position(window,next),"own HWND positioned without focus or Z-order change");
    ma::View fitted{};
    Check(ma::Read(window,simulated,fitted)&&fitted.client.top==simulated.rcWork.top&&fitted.client.bottom==simulated.rcWork.bottom&&!ma::Plan(fitted,next),"client first and last rows now inside work area; second pass is a no-op");
    GetWindowPlacement(window,&after);
    Check(IsZoomed(window)&&EqualRect(&prior.rcNormalPosition,&after.rcNormalPosition),"maximize state and normal restoration rectangle retained");
    Check(GetForegroundWindow()==foreground,"foreground not changed");
    DestroyWindow(window);
    UnregisterClassW(windowClass.lpszClassName,windowClass.hInstance);
    return good ? 0 : 1;
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CheckScopeAndAttempts();
    CheckClientBounds();
    return CheckWindowPlacement();
}
