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
    int x=mi.rcWork.left+std::max(8,int((mi.rcWork.right-mi.rcWork.left-w)/2));
    int y=mi.rcWork.top+std::max(8,std::min(180,int(mi.rcWork.bottom-mi.rcWork.top-h-8)));
    Surface matte(L"One TaskBar · isolated capture field",true,false);
    matte.Place(x-7,y-7,w+14,h+14);matte.Draw([](ID2D1DeviceContext* dc){dc->Clear(D2D1::ColorF(0x15181D));});matte.Show();
    if(!SetWindowPos(window,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE))return false;
    auto until=GetTickCount64()+105;
    do{
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
            if(m.message==WM_TIMER)continue; // leave an intentionally sampled spring frame in place
            TranslateMessage(&m);DispatchMessageW(&m);
        }
        DwmFlush();Sleep(7);
    }while(GetTickCount64()<until);
    HDC dc=GetDC(nullptr);
    const COLORREF pixel=dc?GetPixel(dc,x-3,y-3):CLR_INVALID;
    if(dc)ReleaseDC(nullptr,dc);
    const bool ok=pixel==RGB(0x15,0x18,0x1D) && SaveProbePart(window,client,file);
    SetWindowPos(window,HWND_TOPMOST,original.left,original.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
    matte.Hide();return ok;
}
}
