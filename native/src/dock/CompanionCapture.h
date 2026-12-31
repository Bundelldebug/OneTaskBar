#pragma once
#include "gfx/Surface.h"
#include "PanelProbe.h"
#include "gfx/ProbeScreen.h"
#include <dwmapi.h>
#include <algorithm>
#include <cmath>

namespace otb::companion_capture {
static inline void PaintCaptureBackdrop(UINT32& base, bool& gallery, COLORREF*& span, const int& w, const int& h, const int& margin,
    Surface& matte, ID2D1DeviceContext*& context) {
    context->Clear(D2D1::ColorF(base));
    if (!gallery && !span) return;
    const float s=matte.Scale(), width=float(w+2*margin)/s, height=float(h+2*margin)/s;
    if (span) {
        Com<ID2D1SolidColorBrush> brush;
        if (SUCCEEDED(context->CreateSolidColorBrush(D2D1::ColorF(0x112342),brush.Put()))) {
            context->FillRectangle({26/s,26/s,width/2,height-26/s},brush.Get());
            brush->SetColor(D2D1::ColorF(0xD9B7A8));
            context->FillRectangle({width/2,26/s,width-26/s,height-26/s},brush.Get());
        }
        return;
    }
    const D2D1_GRADIENT_STOP stops[]={
        {0.f,D2D1::ColorF(0x2F5470)}, {.52f,D2D1::ColorF(0x3C466C)}, {1.f,D2D1::ColorF(0x5C3A64)}
    };
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    if (SUCCEEDED(context->CreateGradientStopCollection(stops,3,collection.Put())) &&
        SUCCEEDED(context->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties({0,0},{width,height}),collection.Get(),brush.Put())))
        context->FillRectangle({30/s,30/s,width-30/s,height-30/s},brush.Get());
}

static inline void WaitForCaptureFrame() {
    auto until=GetTickCount64()+150;
    do{
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
            if(m.message==WM_TIMER)continue; // leave an intentionally sampled spring frame in place
            TranslateMessage(&m);DispatchMessageW(&m);
        }
        DwmFlush();Sleep(7);
    }while(GetTickCount64()<until);
}

// Capture just our probe HWND over our own neutral matte. A live copy of the taskbar can
// occupy the real top seam, so never screenshot that part of the desktop as a gallery asset.
inline bool Save(HWND window, RECT client, const std::wstring& file, UINT32 base = 0x15181D,
                 COLORREF* sample = nullptr, bool gallery = false, float sampleY = 68,
                 COLORREF* span = nullptr) {
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);RECT original{};
    if(pid!=GetCurrentProcessId() || !GetWindowRect(window,&original) || IsRectEmpty(&client))return false;
    MONITORINFO mi{sizeof(mi)};if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi))return false;
    const int w=original.right-original.left,h=original.bottom-original.top;
    int x=mi.rcWork.left+std::max(8,int((mi.rcWork.right-mi.rcWork.left-w)/2));
    constexpr int margin=88;
    int y=mi.rcWork.top+std::max(8,std::min(170,int(mi.rcWork.bottom-mi.rcWork.top-h-8)));
    Surface matte(L"One TaskBar · isolated capture field",true,false);
    matte.Place(x-margin,y-margin,w+2*margin,h+2*margin);
    matte.Draw([&](ID2D1DeviceContext* dc) {
        PaintCaptureBackdrop(base, gallery, span, w, h, margin, matte, dc);
    });
    matte.Show();
    if(!SetWindowPos(window,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE))return false;
    WaitForCaptureFrame();
    HDC dc=probe_screen::Read();
    const COLORREF pixel=dc?GetPixel(dc,x-margin+8,y-margin+8):CLR_INVALID;
    const int sy=y+client.top+int(std::lround(sampleY*matte.Scale()));
    if (sample) {
        const int sx=x+(client.left+client.right)/2;
        *sample=dc?GetPixel(dc,sx,sy):CLR_INVALID;
    }
    if (span) {
        const int cw=client.right-client.left;
        for (int i=0;i<2;++i) {
            const int sx=x+client.left+cw*(1+2*i)/4;
            span[i]=dc?GetPixel(dc,sx,sy):CLR_INVALID;
        }
    }
    if(dc)ReleaseDC(nullptr,dc);
    const bool ok=pixel==RGB((base>>16)&255,(base>>8)&255,base&255) &&
        (file.empty() || SaveProbePart(window,client,file));
    SetWindowPos(window,HWND_TOPMOST,original.left,original.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
    matte.Hide();return ok;
}
}
