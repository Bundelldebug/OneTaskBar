#include "PanelProbe.h"

#include <wincodec.h>

#include <string>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Graphics.h"

namespace otb {

namespace {

// Runs the message loop (and the frame clock) for a while.
void Pump(DWORD milliseconds) {
    DWORD until = GetTickCount() + milliseconds;
    MSG message;
    while (GetTickCount() < until) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
        Sleep(4);
    }
}

// The primary screen as a PNG, for looking at the panels afterwards.
bool SaveScreen(const std::wstring& path) {
    int width = GetSystemMetrics(SM_CXSCREEN), height = GetSystemMetrics(SM_CYSCREEN);
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ old = SelectObject(memory, bitmap);
    BitBlt(memory, 0, 0, width, height, screen, 0, 0, SRCCOPY | CAPTUREBLT);
    SelectObject(memory, old);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmap> source;
    Com<IWICStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    bool saved = SUCCEEDED(wic->CreateBitmapFromHBITMAP(bitmap, nullptr, WICBitmapIgnoreAlpha, source.Put())) &&
                 SUCCEEDED(wic->CreateStream(stream.Put())) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
                 SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put())) &&
                 SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(frame.Put(), nullptr)) &&
                 SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->WriteSource(source.Get(), nullptr)) && SUCCEEDED(frame->Commit()) &&
                 SUCCEEDED(encoder->Commit());
    DeleteObject(bitmap);
    return saved;
}

}  // namespace

void RunPanelProbe(StartMenu& start, AppDrawer& drawer, SearchPanel& search, QuickPanel& quick, DetailPanel& detail) {
    // Opens Start, then all apps, the way the dock and "모든 앱" do, and saves the screen after each has settled. No
    // input is sent anywhere.
    LauncherPanel::KeepOnDeactivate(true);
    Pump(4000);  // the icon prefetch finishes first
    std::wstring folder = DataFolder();
    start.Open();
    Pump(700);
    bool startShot = SaveScreen(folder + L"\\native-panel-start.png");
    start.HideNow();
    drawer.Open();
    Pump(700);
    bool drawerShot = SaveScreen(folder + L"\\native-panel-drawer.png");
    drawer.HideNow();
    search.OpenWith(L"");
    Pump(700);
    bool searchShot = SaveScreen(folder + L"\\native-panel-search.png");
    search.OpenWith(L"qmfkdnwj");
    Pump(1800);  // the file search starts 260 ms after the question settles
    bool queryShot = SaveScreen(folder + L"\\native-panel-query.png");
    search.HideNow();
    quick.Open();
    Pump(900);
    bool quickShot = SaveScreen(folder + L"\\native-panel-quick.png");
    quick.Close();
    Pump(400);
    // The media card with the C# media9 check's sample track (no real playback is touched).
    quick.ProbeMedia();
    quick.Open();
    Pump(900);
    bool mediaShot = SaveScreen(folder + L"\\native-panel-quick-media.png");
    quick.Close();
    Pump(400);
    // The Wi-Fi page after its scan (it reads the list; nothing is connected).
    detail.OpenPage(L"wifi");
    Pump(6000);  // the scan waits up to 4.5 s
    bool wifiShot = SaveScreen(folder + L"\\native-panel-wifi.png");
    detail.HideNow();
    Pump(300);
    // The sound page (it reads the outputs; nothing is switched).
    detail.OpenPage(L"sound");
    Pump(900);
    bool soundShot = SaveScreen(folder + L"\\native-panel-sound.png");
    detail.HideNow();
    Pump(300);
    // The Bluetooth page after its scan (registered devices and a short inquiry; nothing is paired or connected).
    detail.OpenPage(L"bluetooth");
    Pump(2000);
    SaveScreen(folder + L"\\native-panel-bluetooth-scanning.png");
    Pump(5000);
    bool bluetoothShot = SaveScreen(folder + L"\\native-panel-bluetooth.png");
    detail.HideNow();
    Pump(300);
    Log("panel-probe", std::string("shots ") + (startShot ? "start " : "") + (drawerShot ? "drawer " : "") + (searchShot ? "search " : "") +
                           (queryShot ? "query " : "") + (quickShot ? "quick " : "") + (mediaShot ? "media " : "") + (wifiShot ? "wifi " : "") + (soundShot ? "sound " : "") + (bluetoothShot ? "bluetooth" : ""));
}

}  // namespace otb
