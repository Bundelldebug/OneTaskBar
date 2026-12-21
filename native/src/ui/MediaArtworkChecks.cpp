#include "ui/MediaCard.h"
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
    Com<ID2D1DeviceContext> a, b;
    Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, a.Put());
    return CheckLargeArtwork(checks, passed, record, b, a);
}
}  // namespace otb
