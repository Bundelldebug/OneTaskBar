#pragma once
#include "gfx/Surface.h"
#include "PanelProbe.h"
#include <dwmapi.h>
#include <algorithm>

namespace otb::companion_capture {
// Capture just our probe HWND over our own neutral matte. A live copy of the taskbar can
// occupy the real top seam, so never screenshot that part of the desktop as a gallery asset.
inline bool Save(HWND window,RECT client,const std::wstring& file){
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);RECT original{};
    if(pid!=GetCurrentProcessId() || !GetWindowRect(window,&original) || IsRectEmpty(&client))return false;
    MONITORINFO mi{sizeof(mi)};if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi))return false;
    const int w=original.right-original.left,h=original.bottom-original.top;
    int x=mi.rcWork.left+std::max(0,int((mi.rcWork.right-mi.rcWork.left-w)/2));
    int y=mi.rcWork.top+std::max(0,std::min(180,int(mi.rcWork.bottom-mi.rcWork.top-h)));
    Surface matte(L"One TaskBar · isolated capture field",true,false);
    matte.Place(x,y,w,h);matte.Draw([](ID2D1DeviceContext* dc){dc->Clear(D2D1::ColorF(0x15181D));});matte.Show();
    if(!SetWindowPos(window,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE))return false;
    DwmFlush();Sleep(32);DwmFlush();
    bool ok=SaveProbePart(window,client,file);
    SetWindowPos(window,HWND_TOPMOST,original.left,original.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
    matte.Hide();return ok;
}
}
