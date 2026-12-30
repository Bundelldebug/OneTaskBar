#include "ui/MediaCard.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "core/Json.h"
#include "core/Log.h"
#include "PanelProbe.h"
#include <filesystem>
#include <fstream>
#include <vector>

namespace otb {
void MediaCard::RenderArtworkFixture(auto& record, auto& a, auto& player, auto& state) {
    Surface surface(L"One TaskBar artwork cache checks", false, false);
    surface.Place(300, 180, 440, 200);
    surface.Draw([&](ID2D1DeviceContext* context) { player.DrawSurface(context, D2D1::RectF(0, 0, 440, 200), 30, state, 1); });
    auto* brush = player.coverTint.Get();
    auto* shape = player.coverShape.Get();
    unsigned prepared = player.artworkBuilds;
    LARGE_INTEGER frequency{}, start{}, end{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&start);
    for (int i = 0; i < 80; ++i) surface.Draw([&](ID2D1DeviceContext* context) { player.DrawSurface(context, D2D1::RectF(0, 0, 440, 200), 30, state, 1); });
    QueryPerformanceCounter(&end);
    record(L"Unchanged animated surface reuses bitmap, tint and geometry", player.artworkBuilds == prepared && brush && shape &&
        brush == player.coverTint.Get() && shape == player.coverShape.Get());
    surface.Show();
    Sleep(200);
    record(L"Actual cached artwork capture saved", SaveProbeWindow(surface.Handle(), DataFolder() + L"\\media-art.png"));
    player.Stop(surface.Handle());
    record(L"Hidden owner releases large cover and device drawing resources", !player.coverBitmap && !player.coverSource && !player.coverDevice && !player.coverTint && !player.coverShape);
    player.PrepareArtwork(a.Get(), state);
    record(L"Retired owner reopens with one fresh upload", player.Cover() && player.artworkBuilds == prepared + 1);
    state.cover.Reset();
    player.PrepareArtwork(a.Get(), state);
    record(L"Missing new cover retires the previous artwork", !player.Cover() && !player.coverSource);
    double milliseconds = (end.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart / 80;
    Log("media-art", "average surface submit milliseconds " + std::to_string(milliseconds));
}

bool MediaCard::CheckLargeArtwork(auto& checks, bool& passed, auto& record, auto& b, auto& a) {
    Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, b.Put());
    if (!a || !b) return false;
    record(L"Five listeners share 60 covers and release the last one on detach", MediaSession::CheckSharing());
    MediaCard player{{1, 2, 3, 4, 5, 6}, 11};
    auto state = Sample();
    // A realistic large cover, not a tiny sample that would conceal hidden-image retention.
    std::vector<BYTE> pixels(2048 * 2048 * 4, 255);
    Com<IWICBitmap> large;
    Graphics::Instance().Wic()->CreateBitmapFromMemory(2048, 2048, GUID_WICPixelFormat32bppPBGRA, 2048 * 4, UINT(pixels.size()), pixels.data(), large.Put());
    state.cover = large.As<IWICBitmapSource>();
    record(L"Large source fixture created", bool(state.cover));
    for (int i = 0; i < 80; ++i) player.PrepareArtwork(i % 2 ? a.Get() : b.Get(), state);
    record(L"Eighty alternate atlas contexts on one device upload the cover once", player.artworkBuilds == 1 && player.Cover());
    auto* unchanged = player.Cover();
    player.PrepareArtwork(a.Get(), state);
    record(L"Unchanged cover reuses its bitmap", unchanged == player.Cover());
    Com<ID2D1Device> otherDevice;
    Com<ID2D1DeviceContext> other;
    Com<ID3D11Device> hardware;
    D3D_FEATURE_LEVEL level;
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, hardware.Put(), &level, nullptr);
    auto dxgi = hardware.As<IDXGIDevice>();
    if (dxgi) Graphics::Instance().D2DFactory()->CreateDevice(dxgi.Get(), otherDevice.Put());
    if (otherDevice) otherDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, other.Put());
    unsigned before = player.artworkBuilds;
    if (other) player.PrepareArtwork(other.Get(), state);
    record(L"A different D2D device gets a new bitmap", other && player.artworkBuilds == before + 1 && player.Cover());
    {
        RenderArtworkFixture(record, a, player, state);
    }
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("bitmapUploads", Json::Of(double(player.artworkBuilds)));
    report.Set("scope", Json::Of(std::wstring(L"Real2048px artwork, same-device alternate contexts, different device,80 actual surface submissions, retirement/reopen; no GC or working-set trim")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"media-art.json", std::ios::binary) << report.Serialize();
    return passed;
}

// What the screen shows of a window.
static std::vector<UINT32> Shown(HWND window) {
    RECT at{};
    GetWindowRect(window, &at);
    const int width = at.right - at.left, height = at.bottom - at.top;
    std::vector<UINT32> pixels(size_t(width) * size_t(height));
    HDC screen = GetDC(nullptr), copy = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ before = SelectObject(copy, bitmap);
    BitBlt(copy, 0, 0, width, height, screen, at.left, at.top, SRCCOPY);
    SelectObject(copy, before);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    GetDIBits(copy, bitmap, 0, UINT(height), pixels.data(), &info, DIB_RGB_COLORS);
    DeleteObject(bitmap);
    DeleteDC(copy);
    ReleaseDC(nullptr, screen);
    return pixels;
}

// A resting card moves its wave and long title as pictures: with the display's frames, looking as when drawn whole.
void MediaCard::CheckPictures(auto& record) {
    constexpr UINT_PTR kTimer = 77;
    constexpr float kWidth = 360, kHeight = 130, kLeft = 12, kTop = 9;
    MediaCard player({1, 2, 3, 4, 5, 6}, kTimer);
    auto state = Sample();
    state.title = L"A title that is a good deal wider than the line it has been given in this card, so that it runs";
    state.duration = 2e6;  // the dot does not move while the two pictures are taken
    state.position = 1e6;
    Surface surface(L"One TaskBar moving card checks", false, false);
    surface.Place(300, 420, int((kWidth + 2 * kLeft) * surface.Scale()), int((kHeight + 2 * kTop) * surface.Scale()));
    int drawings = 0;
    bool stands = false;  // the timer goes unheard
    auto draw = [&] {
        ++drawings;
        surface.Draw([&](ID2D1DeviceContext* context) {
            context->Clear(D2D1::ColorF(.2f, .3f, .4f));
            Hooks hooks;
            hooks.press = [](int, const D2D1_RECT_F&, const std::function<void()>& body) { body(); };
            hooks.spot = [](int, const D2D1_RECT_F&) {};
            hooks.over = &surface;
            player.Draw(context, D2D1::RectF(kLeft, kTop, kLeft + kWidth, kTop + kHeight), 28, state, L"Speakers", surface.Scale(), hooks);
        });
    };
    surface.OnMessage([&](UINT message, WPARAM timer, LPARAM, LRESULT&) {
        if (message != WM_TIMER || timer != kTimer) return false;
        if (!stands && player.Tick(surface.Handle(), true, state)) draw();
        return true;
    });
    player.Reset(-10);  // its arrival is over
    player.Update(surface.Handle(), true, state);
    draw();
    surface.Show();
    RunMessagesFor(600);  // the wave has grown; the title still rests at its beginning
    record(L"A resting card gives its wave and title pictures of their own", player.Lifted() && player.titleLine.Lifted());
    if (!player.Lifted()) return player.Stop(surface.Handle());
    stands = true;
    player.Run(Pace::Still);
    const double held = FrameClock::Milliseconds();
    player.StepPictures(state);
    RunMessagesFor(80);
    const auto apart = Shown(surface.Handle());
    SaveProbeWindow(surface.Handle(), DataFolder() + L"\\media-card-pictures.png");
    // Drawing the whole card comes to its wave a little later than drawing the picture did, so the same moment is looked
    // for within a few milliseconds. The bar has to be the same there to the pixel. Words are set to quarters of a pixel,
    // so the edge of one above it may differ by what a quarter of cover gives through DirectWrite's gamma.
    constexpr int kRounding = 3;  // blending twice rounds twice
    constexpr float kTextGamma = 1.8f;
    const int kWordEdge = int(255 * std::pow(.25f, 1 / kTextGamma));
    constexpr double kLatest = 4, kStep = .25;
    const double began = player.waveStart;
    RECT frame{};
    GetWindowRect(surface.Handle(), &frame);
    const int across = frame.right - frame.left, down = frame.bottom - frame.top;
    const int barTop = int(player.seekRect.top * surface.Scale());
    int differing = INT_MAX;
    double moment = 0;
    bool alone = true;
    for (double late = 0; late <= kLatest && differing; late += kStep) {
        player.Run(Pace::Still);  // the running title had it start again
        player.waveStart = began + FrameClock::Milliseconds() - held + late;
        draw();
        alone = alone && !player.Lifted() && !player.titleLine.Lifted();
        RunMessagesFor(80);
        const auto whole = Shown(surface.Handle());
        int found = 0;
        for (int y = 0; y < down; ++y)
            for (int x = 0; x < across; ++x) {
                const size_t at = size_t(y) * across + x;
                const int allowed = y < barTop ? kWordEdge : kRounding;
                bool same = true;
                for (int shift : {0, 8, 16}) same = same && std::abs(int(whole[at] >> shift & 255) - int(apart[at] >> shift & 255)) <= allowed;
                found += !same;
            }
        if (found < differing) {
            differing = found;
            moment = late;
            SaveProbeWindow(surface.Handle(), DataFolder() + L"\\media-card-whole.png");
        }
    }
    Log("media-card", std::to_string(differing) + " pixels differ, " + std::to_string(moment) + " ms on");
    record(L"A card whose timer stands is drawn whole", alone);
    record(L"Pictures and whole drawing look the same", differing == 0);

    stands = false;
    player.Update(surface.Handle(), true, state);
    RunMessagesFor(300);
    const unsigned waves = wavesDrawn;
    const double from = FrameClock::Milliseconds();
    drawings = 0;
    RunMessagesFor(1000);
    const double seconds = (FrameClock::Milliseconds() - from) / 1000, rate = (wavesDrawn - waves) / seconds;
    Log("media-card", std::to_string(rate) + " waves of " + std::to_string(FrameClock::Instance().Rate()) + " a second, the window " + std::to_string(drawings) + " times");
    record(L"The wave has the display's frames", rate > FrameClock::Instance().Rate() * .8);
    record(L"The window is drawn only as the time goes on", drawings >= 1 && drawings <= 2);
    surface.Draw([](ID2D1DeviceContext*) {});
    record(L"A window drawn without its card keeps no wave", !player.Lifted() && !player.wavePicture.Shown());
    player.Stop(surface.Handle());
}

bool MediaCard::CheckArtwork() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    Json checks = Json::Array();
    bool passed = true;
    auto record = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    CheckPictures(record);
    Com<ID2D1DeviceContext> a, b;
    Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, a.Put());
    return CheckLargeArtwork(checks, passed, record, b, a);
}
}  // namespace otb
