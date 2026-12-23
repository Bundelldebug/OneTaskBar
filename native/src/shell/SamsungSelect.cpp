#include "shell/SamsungSelect.h"
#include "core/Background.h"
#include "core/Com.h"
#include "core/ThreadLocal.h"
#include "core/Log.h"
#include "dock/CompanionFullscreen.h"
#include <dwmapi.h>
#include <appmodel.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <map>
#include <set>
#include <thread>

namespace otb::ai_select {
namespace {
constexpr DWORD KeepOrder=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
constexpr wchar_t SurfaceClass[]=L"OneTaskBar.Native.Surface";
struct PerThread {
    HWND front=nullptr;
    DWORD pid=0;
    bool samsung=false,sweeping=false,sawLayer=false;
    ULONGLONG checked=0,armUntil=0;
    UINT_PTR timer=0;
    ~PerThread(){if(timer)KillTimer(nullptr,timer);}
    struct Entry{HWND hwnd=nullptr; ULONGLONG at=0;};
    std::map<HMONITOR,Entry> layers;
    std::set<HWND> demoted;
};
ThreadLocal<PerThread> stores;
PerThread& State(){return stores.Get();}

bool FamilyMatches(const wchar_t* value){return value&&CompareStringOrdinal(value,-1,Family,-1,TRUE)==CSTR_EQUAL;}
bool Package(DWORD pid){
    if(!pid||pid==GetCurrentProcessId())return false;
    HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!h)return false;
    wchar_t family[160]{};UINT32 n=ARRAYSIZE(family);
    const bool match=GetPackageFamilyName(h,&n,family)==ERROR_SUCCESS&&FamilyMatches(family);
    CloseHandle(h);return match;
}
bool Front(){
    auto& s=State();
    HWND h=GetForegroundWindow();DWORD pid=0;
    if(h)GetWindowThreadProcessId(h,&pid);
    const auto now=GetTickCount64();
    if(pid!=s.pid || now-s.checked>1500){
        s.samsung=Package(pid);
        s.pid=pid;s.checked=now;s.layers.clear();
    }
    if(s.front!=h){s.front=h;s.layers.clear();}
    return s.samsung;
}
bool SurfaceWindow(HWND w){
    DWORD pid=0;GetWindowThreadProcessId(w,&pid);
    wchar_t cls[64]{};return pid==GetCurrentProcessId()&&GetClassNameW(w,cls,ARRAYSIZE(cls))&&wcscmp(cls,SurfaceClass)==0;
}
struct Query{DWORD pid;HMONITOR monitor;HWND result=nullptr;};
bool Matches(HWND w,DWORD pid,HMONITOR m){
    DWORD id=0;GetWindowThreadProcessId(w,&id);
    return id==pid && IsWindowVisible(w) && !IsIconic(w) && companion_fullscreen::CoversMonitor(w,m);
}
BOOL CALLBACK FindLayer(HWND w,LPARAM v){
    auto& q=*reinterpret_cast<Query*>(v);
    if(!Matches(w,q.pid,q.monitor))return TRUE;
    q.result=w;return FALSE;
}
HWND Layer(HMONITOR m){
    if(!m || !Front())return nullptr;
    auto& s=State();auto& cached=s.layers[m];const auto now=GetTickCount64();
    if(now-cached.at<90 && (!cached.hwnd || IsWindow(cached.hwnd)))return cached.hwnd;
    Query q{s.pid,m};
    if(Matches(s.front,s.pid,m))q.result=s.front;
    else EnumWindows(FindLayer,reinterpret_cast<LPARAM>(&q)); // selector toolbar may be the focused sibling
    cached={q.result,now};return q.result;
}
void Schedule();
void Remember(HWND owned,HWND layer){
    if((GetWindowLongPtrW(owned,GWL_EXSTYLE)&WS_EX_TOPMOST) && !(GetWindowLongPtrW(layer,GWL_EXSTYLE)&WS_EX_TOPMOST))
        State().demoted.insert(owned);
}
void PutBelow(HWND own,HWND layer){
    // If the Samsung layer is already above this host, leave *all* existing relative Z order alone.
    for(auto above=GetWindow(own,GW_HWNDPREV);above;above=GetWindow(above,GW_HWNDPREV))if(above==layer)return;
    Remember(own,layer);
    SetWindowPos(own,layer,0,0,0,0,KeepOrder);
}
BOOL CALLBACK YieldWindow(HWND own,LPARAM){
    if(!IsWindowVisible(own)||!SurfaceWindow(own))return TRUE;
    if(auto layer=Layer(MonitorFromWindow(own,MONITOR_DEFAULTTONULL))){State().sawLayer=true;PutBelow(own,layer);}
    return TRUE;
}
void CALLBACK Poll(HWND,UINT,UINT_PTR,DWORD){
    RefreshOrder();
    auto& s=State();
    if(!s.sawLayer && s.demoted.empty() && GetTickCount64()>=s.armUntil){
        KillTimer(nullptr,s.timer);s.timer=0;
    }
}
void Schedule(){if(!State().timer)State().timer=SetTimer(nullptr,0,180,Poll);}
}

bool IsSelectorWindow(HWND w){
    DWORD pid=0;
    if(!w||!GetWindowThreadProcessId(w,&pid))return false;
    return pid==State().pid&&GetTickCount64()-State().checked<1200?State().samsung:Package(pid);
}

void Start(){
    // No app flight, reuse/foreground shortcut, sibling process, screenshot or unverified protocol flags.
    // The owner may already have a sticky result; a fresh activation must open a selection again.
    State().armUntil=GetTickCount64()+4000;
    Schedule();
    background::Run("SamsungSelect.Start", []{
        const HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
        HRESULT hr=init;
        if(SUCCEEDED(init)){
            DwmFlush(); // panel's final HideNow has reached the compositor before Samsung takes its preview
            {
                Com<IApplicationActivationManager> manager;
                hr=CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,
                                    IID_IApplicationActivationManager,manager.PutVoid());
                if(SUCCEEDED(hr)){
                    CoAllowSetForegroundWindow(manager.Get(),nullptr);
                    DWORD pid=0;hr=manager->ActivateApplication(App,nullptr,AO_NOERRORUI,&pid);
                }
            }
            CoUninitialize();
        }
        if(FAILED(hr)){
            // Fall back to the very same installed AppsFolder identity, never an arbitrary protocol handler or executable.
            const std::wstring file=std::wstring(L"shell:AppsFolder\\")+App;
            SHELLEXECUTEINFOW se{sizeof(se)};
            se.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
            se.lpVerb=L"open";se.lpFile=file.c_str();se.nShow=SW_SHOWNORMAL;
            if(!ShellExecuteExW(&se))Log("ai-select","could not activate installed Samsung selection: "+std::to_string(GetLastError()));
        }
    });
}
void RefreshOrder(){
    auto& s=State();if(s.sweeping)return;
    const bool vendor=Front();
    s.sawLayer=false;
    if(!vendor && s.demoted.empty())return;
    s.sweeping=true;
    for(auto i=s.demoted.begin();i!=s.demoted.end();){
        const HWND w=*i;
        if(SurfaceWindow(w)){
            if(vendor && Layer(MonitorFromWindow(w,MONITOR_DEFAULTTONULL))){++i;continue;}
            SetWindowPos(w,HWND_TOPMOST,0,0,0,0,KeepOrder);
        }
        i=s.demoted.erase(i);
    }
    if(vendor){
        EnumThreadWindows(GetCurrentThreadId(),YieldWindow,0);
        if(s.sawLayer)Schedule();
    }
    s.sweeping=false;
}
namespace {
RECT ProposedRect(RECT r,const WINDOWPOS& p){
    const LONG w=(p.flags&SWP_NOSIZE)?r.right-r.left:p.cx,h=(p.flags&SWP_NOSIZE)?r.bottom-r.top:p.cy;
    if(!(p.flags&SWP_NOMOVE)){r.left=p.x;r.top=p.y;}
    r.right=r.left+w;r.bottom=r.top+h;
    return r;
}
}
void BeforePosition(HWND own,WINDOWPOS& p){
    if(State().sweeping || (p.flags&SWP_NOZORDER) || (p.hwndInsertAfter!=HWND_TOPMOST&&p.hwndInsertAfter!=HWND_TOP) ||
       !Front())return;
    RECT r{};if(!GetWindowRect(own,&r))return;
    r=ProposedRect(r,p);
    if(auto layer=Layer(MonitorFromRect(&r,MONITOR_DEFAULTTONULL))){
        Remember(own,layer);p.hwndInsertAfter=layer;Schedule();
    }
}
void Retire(HWND own){State().demoted.erase(own);}

static void CheckSelectionLayer(bool& isolated, bool& full, bool& partial, bool& behind, bool& unchanged) {
    const std::wstring name=L"OTB.AISelect.Check."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());
    HDESK original=GetThreadDesktop(GetCurrentThreadId());
    HDESK isolatedDesktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!isolatedDesktop)return;
    if(!SetThreadDesktop(isolatedDesktop)){CloseDesktop(isolatedDesktop);return;}
    isolated=true;
    auto previous=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    MONITORINFO mi{sizeof(mi)};const auto mon=MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY);
    if(GetMonitorInfoW(mon,&mi)){
        const RECT r=mi.rcMonitor;
        auto create=[&](int x,int y,int w,int h){return CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
            L"STATIC",nullptr,WS_POPUP|WS_VISIBLE,x,y,w,h,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);};
        HWND layer=create(r.left,r.top,r.right-r.left,r.bottom-r.top);
        HWND toolbar=create(r.left+8,r.top+16,92,28),shelf=create(r.left+2,r.top+6,112,30);
        if(layer&&shelf&&toolbar){
            full=Matches(layer,GetCurrentProcessId(),mon);
            partial=!Matches(toolbar,GetCurrentProcessId(),mon);
            Query query{GetCurrentProcessId(),mon};EnumDesktopWindows(isolatedDesktop,FindLayer,reinterpret_cast<LPARAM>(&query));
            full=full&&query.result==layer;
            RECT a{},b{};GetWindowRect(layer,&a);
            SetWindowPos(shelf,HWND_TOPMOST,0,0,0,0,KeepOrder);
            PutBelow(shelf,layer);
            behind=GetWindow(shelf,GW_HWNDPREV)==layer;
            GetWindowRect(layer,&b);
            unchanged=EqualRect(&a,&b)&&a.left==r.left&&a.top==r.top&&a.right==r.right&&a.bottom==r.bottom;
        }
        if (shelf)
            DestroyWindow(shelf);
        if (toolbar)
            DestroyWindow(toolbar);
        if (layer)
            DestroyWindow(layer);
    }
    if(previous)SetThreadDpiAwarenessContext(previous);
    SetThreadDesktop(original);CloseDesktop(isolatedDesktop);
}

bool Check(std::string& report){
    bool pass=true;
    const auto expect=[&](bool value,const char* line){report+=(value?"PASS ":"FAIL ")+std::string(line)+"\n";pass&=value;};
    std::wstring calls;
    const auto launch=[&]{calls+=L'!';};
    const auto retire=[&]{calls+=L'-';};
    expect(FromQuick(App,retire,launch)&&FromQuick(App,retire,launch)&&calls==L"-!-!",
        "each press retires Quick settings before requesting a new selector (including an existing result)");
    expect(!FromQuick(L"unrelated.SmartSelect_3c1yjt4zspk6g!App",retire,launch)&&
           !FromQuick(L"",retire,launch)&&!IsApp(std::wstring(App)+L".test")&&calls==L"-!-!",
        "no launch or panel changes for absent/ambiguous third-party packages");
    expect(FamilyMatches(Family)&&!FamilyMatches(L"AISelect.exe")&&!FamilyMatches(L"OtherVendor.SmartSelect_3c1yjt4zspk6g"),
        "runtime identity is the signed Samsung package family, not a lookalike executable name");
    bool coordinates=true;
    for(int dpi:{96,120,144,192}){
        RECT old{100,90,100+MulDiv(128,dpi,96),90+MulDiv(36,dpi,96)};
        WINDOWPOS next{};next.x=-2560;next.y=-298;next.cx=MulDiv(128,dpi,96);next.cy=MulDiv(36,dpi,96);
        RECT moved=ProposedRect(old,next);
        next.flags=SWP_NOSIZE;RECT slide=ProposedRect(old,next);
        next.flags=SWP_NOMOVE|SWP_NOSIZE;RECT fixed=ProposedRect(old,next);
        coordinates&=moved.left==-2560&&moved.top==-298&&moved.right-moved.left==MulDiv(128,dpi,96)&&
            EqualRect(&slide,&moved)&&EqualRect(&fixed,&old);
    }
    expect(coordinates,"proposed monitor is chosen from physical coordinates, including negative origins at 100/125/150/200 percent");
    // The desktop is never switched in. Only fixture HWNDs are created; production package activation, input,
    // clipboard and desktop-pixel capture are not used. Running on a worker avoids rebinding the UI's desktop.
    bool isolated=false,full=false,partial=false,behind=false,unchanged=false;
    std::thread fixture([&]{
        CheckSelectionLayer(isolated, full, partial, behind, unchanged);
    });
    fixture.join();
    expect(isolated&&full&&partial,"real HWND selection layer covers rcMonitor; small focused toolbar is never the capture canvas");
    expect(behind&&unchanged,"owned shelf moves below the selector without changing its physical four edges");
    return pass;
}
}
