#include "dock/Dock.h"
#include "dock/DexLayout.h"
#include "dock/TopBar.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include "PanelProbe.h"
#include <cmath>
#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <roapi.h>
#include <winstring.h>
#include <filesystem>
#include <fstream>

namespace otb {
namespace {
// Take a Windows Graphics Capture item for exactly the process-owned HWND. No screen
// DC or monitor capture is used; transparent pixels are flattened over our own matte.
namespace cap=ABI::Windows::Graphics::Capture;
namespace dx=ABI::Windows::Graphics::DirectX;
struct DxgiAccess : IUnknown { virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID,void**)=0; };
constexpr GUID kDxgiAccess={0xa9b3d012,0x3df2,0x4ee3,{0xb8,0xd1,0x86,0x95,0xf4,0x57,0xd3,0xc1}};
void FlushFrame(){
    MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
        if(m.message!=WM_TIMER){TranslateMessage(&m);DispatchMessageW(&m);}
    }
    DwmFlush();Sleep(8);
}
template<class T> Com<T> Factory(const wchar_t* cls){
    HSTRING_HEADER hdr{};HSTRING name{};Check(WindowsCreateStringReference(cls,UINT32(wcslen(cls)),&hdr,&name),"capture class");
    Com<T> out;Check(RoGetActivationFactory(name,__uuidof(T),out.PutVoid()),"capture factory");return out;
}
struct CloseCapture{Com<ABI::Windows::Foundation::IClosable> object;~CloseCapture(){if(object)object->Close();}};
bool CaptureOwned(HWND window,const std::wstring& file) {
    DWORD pid=0;RECT old{};GetWindowThreadProcessId(window,&pid);
    if(pid!=GetCurrentProcessId()||!IsWindowVisible(window)||!GetWindowRect(window,&old))return false;
    MONITORINFO mi{sizeof(mi)};if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi))return false;
    const LONG w=old.right-old.left,h=old.bottom-old.top,x=mi.rcMonitor.left+(mi.rcMonitor.right-mi.rcMonitor.left-w)/2,y=mi.rcWork.top+100;
    Surface matte(L"One TaskBar - isolated DeX capture",true);matte.Place(x,y-12,w,h+24);
    matte.Draw([](auto* c){c->Clear(D2D1::ColorF(0x405768));});matte.Show();
    struct RestorePos{HWND w;RECT r;~RestorePos(){SetWindowPos(w,HWND_TOPMOST,r.left,r.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE);}}restore{window,old};
    if(!SetWindowPos(window,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE))return false;
    try {
        for(int i=0;i<4;i++)FlushFrame();
        auto factory=Factory<IGraphicsCaptureItemInterop>(L"Windows.Graphics.Capture.GraphicsCaptureItem");
        Com<cap::IGraphicsCaptureItem> item;
        Check(factory->CreateForWindow(window,__uuidof(cap::IGraphicsCaptureItem),item.PutVoid()),"capture owned HWND");
        ABI::Windows::Graphics::SizeInt32 size{};Check(item->get_Size(&size),"capture size");
        if(size.Width<1 || size.Height<1 || size.Width>w+2 || size.Height>h+2)return false;
        Com<ID3D11Device> device;Com<ID3D11DeviceContext> ctx;
        Check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,device.Put(),nullptr,ctx.Put()),"capture D3D device");
        using Wrap=HRESULT(WINAPI*)(IDXGIDevice*,IInspectable**);
        auto wrap=reinterpret_cast<Wrap>(GetProcAddress(GetModuleHandleW(L"d3d11.dll"),"CreateDirect3D11DeviceFromDXGIDevice"));
        if(!wrap)return false;
        Com<IInspectable> inspect;
        Check(wrap(device.As<IDXGIDevice>().Get(),inspect.Put()),"wrap capture device");
        auto statics=Factory<cap::IDirect3D11CaptureFramePoolStatics2>(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool");
        Com<cap::IDirect3D11CaptureFramePool> pool;
        Check(statics->CreateFreeThreaded(inspect.As<dx::Direct3D11::IDirect3DDevice>().Get(),dx::DirectXPixelFormat_B8G8R8A8UIntNormalized,2,size,pool.Put()),"capture pool");
        CloseCapture closePool{pool.As<ABI::Windows::Foundation::IClosable>()};
        Com<cap::IGraphicsCaptureSession> session;Check(pool->CreateCaptureSession(item.Get(),session.Put()),"capture session");
        CloseCapture closeSession{session.As<ABI::Windows::Foundation::IClosable>()};
        if(auto s=session.As<cap::IGraphicsCaptureSession2>())s->put_IsCursorCaptureEnabled(false);
        Check(session->StartCapture(),"start capture");Com<cap::IDirect3D11CaptureFrame> frame;
        const auto until=GetTickCount64()+2200;
        do{FlushFrame();Check(pool->TryGetNextFrame(frame.Put()),"capture frame");}while(!frame&&GetTickCount64()<until);
        if(!frame){Log("dex-capture","no owned frame");return false;}
        Com<dx::Direct3D11::IDirect3DSurface> src;Check(frame->get_Surface(src.Put()),"capture surface");
        Com<DxgiAccess> access;Check(src->QueryInterface(kDxgiAccess,access.PutVoid()),"frame DXGI interface");
        Com<ID3D11Texture2D> texture;Check(access->GetInterface(__uuidof(ID3D11Texture2D),texture.PutVoid()),"frame texture");
        D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(d.Width<UINT(size.Width)||d.Height<UINT(size.Height))return false;
        Com<ID3D11Texture2D> staging;Check(device->CreateTexture2D(&d,nullptr,staging.Put()),"readback texture");
        ctx->CopyResource(staging.Get(),texture.Get());D3D11_MAPPED_SUBRESOURCE mapped{};
        Check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"map readback");
        const UINT width=UINT(size.Width),height=UINT(size.Height),pitch=width*4;
        std::vector<BYTE> pixels(size_t(pitch)*height);int low=255,high=0;
        for(UINT row=0;row<height;row++){
            auto* dest=pixels.data()+row*pitch;auto* source=static_cast<const BYTE*>(mapped.pData)+row*mapped.RowPitch;
            for(UINT col=0;col<width;col++,dest+=4,source+=4){
                for(int k=0;k<3;k++)dest[k]=BYTE(std::min(255,source[k]+((255-source[3])*int((0x405768>>(8*k))&255)+127)/255));
                dest[3]=255;low=std::min(low,int(dest[1]));high=std::max(high,int(dest[1]));
            }
        }
        ctx->Unmap(staging.Get(),0);
        if(high-low<12){Log("dex-capture","blank owned frame");return false;}
        auto* wic=Graphics::Instance().Wic();Com<IWICBitmap> bitmap;Com<IWICStream> stream;Com<IWICBitmapEncoder> enc;Com<IWICBitmapFrameEncode> png;
        Check(wic->CreateBitmapFromMemory(width,height,GUID_WICPixelFormat32bppBGRA,pitch,UINT(pixels.size()),pixels.data(),bitmap.Put()),"capture bitmap");
        Check(wic->CreateStream(stream.Put()),"capture file");Check(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE),"open capture file");
        Check(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,enc.Put()),"PNG encoder");Check(enc->Initialize(stream.Get(),WICBitmapEncoderNoCache),"PNG stream");
        Check(enc->CreateNewFrame(png.Put(),nullptr),"PNG frame");Check(png->Initialize(nullptr),"PNG init");Check(png->WriteSource(bitmap.Get(),nullptr),"PNG pixels");
        Check(png->Commit(),"PNG frame commit");Check(enc->Commit(),"PNG commit");return true;
    }catch(const HrError& e){Log("dex-capture",std::string(e.what)+" "+std::to_string(long(e.hr)));return false;}
}

}
bool Dock::CheckDex() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    fixture.Set("UIVersion",Json::Of(95.));fixture.Set("CompanionTopBar",Json::Of(false));
    fixture.Set("DockAppsLeft",Json::Of(false));fixture.Set("DockAlignLeft",Json::Of(false));
    fixture.Set("DexDesktop", Json::Of(true));
    fixture.Set("DockSizePercent", Json::Of(100.0));
    fixture.Set("DockAutoHide", Json::Of(false));
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    auto closeTo = [](float a, float b) { return std::abs(a - b) < .1f; };
    const auto planned=dex::Resolve(1920,4,4,0,false);
    record(L"DeX 1920 DIP: four app slots centered with 20 DIP clear between 28 DIP icons",
        closeTo((planned.left+planned.right)/2,960) && planned.visible==4&&!planned.more && closeTo(dex::Pitch-28,20));
    bool fits=true;
    for(float dpi:{1.f,1.25f,1.5f,2.f})for(float zoom:{.8f,1.f,1.4f})for(float pixels:{900.f,1280.f,1920.f,2560.f,3840.f}){
        float sw=pixels/(dpi*zoom);for(size_t n:{size_t(0),size_t(4),size_t(23),size_t(75)})for(bool left:{false,true}){
            const auto row=dex::Resolve(sw,n,n/2,116/zoom,left);fits&=row.left>=0 && row.right<=row.navLeft+.01f &&
                row.start>=row.pill && row.grid>row.start && row.visible<=n && row.more==(row.visible<n);
        }
    }
    record(L"Measured reservations remain disjoint over 480 width/DPI/zoom/alignment/count combinations",fits);
    float bandHeight = style::Version() == 95 ? 26.f : 36.f;
    float panelTop = style::Version() == 95 ? 34.f : 42.f;
    record(L"Topbar and panel reference geometry", closeTo(TopBar::Height(), bandHeight) && closeTo(TopBar::PanelTop(), panelTop));
    HWND active = GetForegroundWindow();
    RECT workBefore{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workBefore, 0);
    {
        Dock dock(false);
        // Populate only the fixture, without launching apps or persisting pins.
        dock.all.clear();
        for (int i = 0; i < 4; ++i) {
            Pin pin;
            pin.key = L"dex-fixture-" + std::to_wstring(i);
            pin.name = L"Reference app";
            pin.target = L"C:\\Windows\\explorer.exe";
            dock.all.push_back(Item{pin, {}, true});
        }
        dock.Layout();
        dock.DrawApps();
        RECT bounds{};
        GetWindowRect(dock.apps.Handle(), &bounds);
        float scale = dock.apps.Scale();
        record(L"Actual full-width dock stays 42 DIP high", closeTo(float(bounds.bottom - bounds.top) / scale, 42));
        record(L"Pinned-only group has no phantom gap", closeTo(dock.groupGap, 0) && closeTo(dock.ItemX(1) - dock.ItemX(0), dex::Pitch));
        record(L"Finder and app grid have distinct hit areas", dock.HitDex(dock.dexLeft + 60) == kSearchSlot &&
            dock.HitDex(dock.dexLeft + dock.dexRow.grid + 17) == kDexAppsSlot && dock.HitDex(dock.ItemX(0) + 19) == -1);
        float back = dock.appsWidth - dex::NavEnd - dex::NavKey / 2;
        record(L"Three separate navigation targets", dock.HitDex(back) == kDexBackSlot &&
            dock.HitDex(back - dex::NavKey) == kDexShowSlot && dock.HitDex(back - 2 * dex::NavKey) == kDesktopsSlot);
        dock.all.back().pinned = false;
        dock.Layout();
        record(L"Running group hit geometry includes the separator", closeTo(dock.groupGap, 20) && closeTo(dock.ItemX(3) - dock.ItemX(2), dex::Pitch+dex::GroupGap));
        dock.DrawApps();
        TopBar top(false);
        top.ProbeMedia();
        RECT band{};
        GetWindowRect(top.LeftWindow(), &band);
        record(L"Actual topbar uses the selected reference band height", closeTo(float(band.bottom - band.top) / scale, bandHeight));
        // Let the compositor present owned surfaces; send no input to the desktop.
        ULONGLONG end = GetTickCount64() + 180;
        while (GetTickCount64() < end) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
            Sleep(6);
        }
        record(L"Dock capture saved", CaptureOwned(dock.apps.Handle(), DataFolder() + L"\\dex-dock.png"));
        record(L"Clock capture saved", CaptureOwned(top.LeftWindow(), DataFolder() + L"\\dex-clock.png"));
        top.CloseMedia();
        int starts=0,apps=0,finders=0;
        dock.startAction=[&]{++starts;};dock.appsAction=[&]{++apps;};dock.searchAction=[&]{++finders;};
        for(int key:{kDexStartSlot,kDexAppsSlot,kSearchSlot}){
            const auto b=dock.DexSlot(key);dock.Click(dock.HitItem(int((b.left+b.right)*scale*.5f)));
        }
        record(L"Three separately painted keys invoke Start, app drawer and Finder exactly once",starts==1&&apps==1&&finders==1);
        fixture.Set("DexDesktop",Json::Of(false));fixture.Set("CompanionTopBar",Json::Of(true));
        bool saved=data::Save(L"settings.json",fixture);style::Reload();dock.Layout();dock.DrawApps();
        record(L"Actual companion lower face captured over the same owned matte",CaptureOwned(dock.apps.Handle(),DataFolder()+L"\\dex-companion-lower.png"));
        GetWindowRect(dock.apps.Handle(),&bounds);
        MONITORINFO where{sizeof(where)};GetMonitorInfoW(dock.Monitor(),&where);
        record(L"Companion selects only the identical full-width lower renderer; upper remains its 48-DIP shell",
            saved && !style::dexStyle&&style::DexLowerBar()&&style::companionBar&&TopBar::Height()==48 &&
            bounds.left==where.rcMonitor.left&&bounds.right==where.rcMonitor.right&&closeTo((bounds.bottom-bounds.top)/scale,42) &&
            !dock.start.Visible()&&closeTo(dock.ItemX(1)-dock.ItemX(0),dex::Pitch));
        dock.ReserveLowerWidgets(128);RECT widget{};record(L"Real lower widget lane remains beside Finder and independent of upper status HWND",
            dock.LowerWidgetLane(widget)&&widget.right-widget.left>=MulDiv(126,GetDpiForWindow(dock.apps.Handle()),96)&&
            widget.top>=bounds.top&&widget.bottom<=bounds.bottom&&widget.right<=bounds.left+int(dock.dexLeft*scale));
        dock.appsLeft=true;dock.Layout();RECT anchor{};
        record(L"Left alignment keeps its real Start anchor and leaves widget room",
            dock.StartLeftRect(anchor)&&anchor.left>=widget.left&&dock.HitDex(dock.dexLeft+dock.dexRow.start+16)==kDexStartSlot);
        dock.forcedCapacity=3;dock.Layout();
        const auto more=dock.MoreKey();
        record(L"Three slots show two apps and a real More button, all remaining apps accessible",
            dock.items.size()==2&&dock.hidden.size()==2&&dock.HitItem(int((dock.moreX+dock.pitch/2)*scale))==kMoreSlot&&
            more.right<=bounds.left+LONG(dock.dexRow.navLeft*scale));
        dock.ToggleOverflow();record(L"Actual More key opens the native overflow flyout",dock.overflow&&dock.overflow->Visible());
        if(dock.overflow)dock.overflow->Close();
        auto pos=dock.AppColumn(dock.ItemX(1),dock.pitch);
        auto drop=dock.DropAt({pos.right-3,(pos.top+pos.bottom)/2});
        auto nav=dock.DropAt({bounds.right-LONG(20*scale),(bounds.top+bounds.bottom)/2});
        record(L"Reorder uses painted slot centers, excludes navigation and does not change user pins",
            drop.inside&&drop.after&&drop.target==dock.items[1].pin.key&&!nav.inside);
        dock.lowerLaneChanged=nullptr;
    }
    RECT workAfter{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workAfter, 0);
    record(L"Probe leaves foreground and work area unchanged", GetForegroundWindow() == active && EqualRect(&workBefore, &workAfter));
    record(L"Copied preferences restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Reference dimensions, actual owned DeX surfaces and hit areas; no app launch or global keyboard/mouse input")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"dex.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
