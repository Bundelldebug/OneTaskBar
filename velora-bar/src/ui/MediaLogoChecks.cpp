#include "ui/MediaLogo.h"
#include "ui/MediaCard.h"
#include "ui/Draw.h"
#include "ui/Style.h"
#include "gfx/Surface.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/Icons.h"
#include "shell/Pins.h"
#include "PanelProbe.h"
#include <cmath>
#include <filesystem>
#include <fstream>

namespace otb {
void MediaLogo::DrawLogoGallery(std::wstring& inert, auto& record, auto& logo) {
    Surface gallery(L"One TaskBar media logo quality checks", false, false);
    gallery.Place(260, 140, 980, 640);
    MediaSession::State sample = MediaCard::Sample();
    sample.appId = inert;
    MediaCard compact{{1, 2, 3, 4, 5, 6}, 0}, poster{{1, 2, 3, 4, 5, 6}, 0};
    poster.SetPoster(360, false);
    MediaCard::Hooks hooks{[](int, const D2D1_RECT_F&, const std::function<void()>& body) { body(); }, [](int, const D2D1_RECT_F&) {}};
    gallery.Draw([&](ID2D1DeviceContext* draw) {
        draw->Clear(D2D1::ColorF(0x283642));
        compact.Draw(draw, D2D1::RectF(28, 40, 408, 204), 30, sample, L"", gallery.Scale(), hooks);
        poster.Draw(draw, D2D1::RectF(488, 30, 888, 568), 30, sample, L"", gallery.Scale(), hooks);
        draw::Label(draw, L"Compact player", 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(28, 8, 408, 35), D2D1::ColorF(0xFFFFFF), false);
        draw::Label(draw, L"Poster player", 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(488, 0, 888, 28), D2D1::ColorF(0xFFFFFF), false);
        for (int i = 0; i < 4; ++i) {
            float edge = 25 * (1 + i * .5f), x = 45 + i * 88.f;
            if (auto* bitmap = logo.Get(draw, inert, edge)) draw->DrawBitmap(bitmap, D2D1::RectF(x, 285, x + edge, 285 + edge), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        }
    });
    gallery.Show();
    ULONGLONG until = GetTickCount64() + 250;
    while (GetTickCount64() < until) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        Sleep(8);
    }
    record(L"Actual compact and poster player capture saved", SaveProbeWindow(gallery.Handle(), DataFolder() + L"\\media-logo.png"));
}

bool MediaLogo::CheckMissingLogo(std::wstring& inert, bool& passed, auto& checks, auto& record) {
    Com<ID2D1DeviceContext> context;
    Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, context.Put());
    if (!context) return false;
    MediaLogo logo;
    record(L"Absent media identity has no source icon", !logo.Get(context.Get(), L"", 25));
    for (float dpi : {1.f, 1.25f, 1.5f, 2.f}) {
        context->SetDpi(96 * dpi, 96 * dpi);
        for (float zoom : {1.f, 1.8f}) {
            context->SetTransform(D2D1::Matrix3x2F::Scale(zoom, zoom) * D2D1::Matrix3x2F::Rotation(23));
            int physical = PixelSize(context.Get(), 25);
            record(L"Poster logo request covers physical pixels at DPI and fullscreen zoom", physical >= int(std::ceil(25 * zoom * dpi)) && physical <= 256);
            auto* bitmap = logo.Get(context.Get(), inert, 25);
            auto size = bitmap ? bitmap->GetPixelSize() : D2D1::SizeU(0, 0);
            record(L"Actual icon bitmap covers the requested poster pixels", size.width >= unsigned(physical) && size.height >= unsigned(physical));
            record(L"Unchanged request reuses the icon", bitmap && logo.Get(context.Get(), inert, 25) == bitmap);
        }
    }
    context->SetDpi(96, 96);
    context->SetTransform(D2D1::Matrix3x2F::Scale(1.8f, 1.8f));
    record(L"Poster request exceeds the old fixed14-DIP raster", PixelSize(context.Get(), 25) > int(14 * 1.8f));
    {
        DrawLogoGallery(inert, record, logo);
    }
    logo.Reset();
    Icons::Clear();
    record(L"Inert copied executable retired without launching", DeleteFileW(inert.c_str()) != FALSE);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Actual owned player surfaces, icon bitmap sizes/cache,100/125/150/200 percent DPI and1.8x zoom; copied executable read for its icon only")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"media-logo.json", std::ios::binary) << report.Serialize();
    return passed;
}

bool MediaLogo::Check() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    style::Reload();
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr, executable, 32768);
    std::wstring inert = LegacyDataFolder() + L"\\media-logo-fixture.exe";
    bool passed = CopyFileW(executable, inert.c_str(), FALSE) != FALSE;
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    return CheckMissingLogo(inert, passed, checks, record);
}
}  // namespace otb
