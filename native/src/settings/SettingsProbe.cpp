#include "settings/SettingsProbe.h"
#include "settings/SettingsArt.h"
#include "settings/SettingsWindow.h"
#include "PanelProbe.h"
#include "shell/DataStore.h"
#include "system/SoftwareUpdate.h"
#include "ui/DockLook.h"
#include "ui/Draw.h"
#include "ui/Style.h"
#include "gfx/FrameClock.h"
#include "gfx/BackdropEffect.h"
#include "core/Log.h"
#include "core/CheckPart.h"
#include "gfx/ProbeScreen.h"

#include <cmath>
#include <filesystem>
#include <fstream>

namespace otb::settings {
namespace {
void Pump(DWORD duration) {
    ULONGLONG until = GetTickCount64() + duration;
    while (GetTickCount64() < until) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active())
            FrameClock::Instance().Tick();
        Sleep(4);
    }
}
double Contrast(const RECT& region) {
    HDC screen = probe_screen::Read();
    HDC memory = CreateCompatibleDC(screen);
    int width = region.right - region.left, height = region.bottom - region.top;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    HGDIOBJ old = bitmap ? SelectObject(memory, bitmap) : nullptr;
    bool captured = bitmap && BitBlt(memory, 0, 0, width, height, screen, region.left, region.top, SRCCOPY | CAPTUREBLT);
    GdiFlush();
    double sum = 0, square = 0, count = 0;
    for (int y = 0; captured && y < height; y += 8) {
        for (int x = 0; x < width; x += 4) {
            const BYTE* pixel = static_cast<const BYTE*>(pixels) + (y * width + x) * 4;
            double grey = (pixel[0] + pixel[1] + pixel[2]) / 3.0;
            sum += grey;
            square += grey * grey;
            ++count;
        }
    }
    if (old)
        SelectObject(memory, old);
    if (bitmap)
        DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return count ? std::sqrt(std::max(0.0, square / count - (sum / count) * (sum / count))) : -1;
}
}

static void CheckPageScroll(Json& original, bool& passed, Json& controls, Json& navigation, Json& pictures) {
    SettingsWindow window;
    window.action = [](const std::string&, int) { return std::wstring(); };
    window.state = [](const std::string&) { return false; };
    window.Open();
    controls = window.ProbeControls();
    for (const auto& control : controls.Items())
        passed = control["passed"].Bool() && passed;
    passed = data::Save(L"settings.json", original) && passed;
    window.Reload();
    style::Reload();
    navigation = window.ProbeNavigation();
    for (const auto& check : navigation.Items())
        passed = check["passed"].Bool() && passed;
    SetWindowPos(window.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    for (int page = 0; page < window.ProbePages(); ++page) {
        if (!window.ProbePage(page, 0))
            continue;
        for (int scroll : {0, 100000}) {
            window.ProbePage(page, float(scroll));
            Pump(80);
            std::wstring name = L"settings-" + std::to_wstring(page) + (scroll ? L"-bottom.png" : L"-top.png");
            bool saved = SaveProbeWindow(window.Handle(), DataFolder() + L"\\" + name);
            passed = passed && saved;
            pictures.Push(Json::Of(name));
        }
    }
    // Every page was drawn from top to bottom: an icon nothing draws would be an empty badge.
    const std::string& unknown = UnknownIcons();
    Json icons = Json::Object();
    icons.Set("name", Json::Of(std::wstring(L"every icon exists")));
    icons.Set("passed", Json::Of(unknown.empty()));
    icons.Set("missing", Json::Of(std::wstring(unknown.begin(), unknown.end())));
    navigation.Push(std::move(icons));
    passed = unknown.empty() && passed;
    window.Hide();
}

static void CheckContrastCache(bool& passed, Json& materials, Surface& glass, double& weak, double& strong, int& radius,
    bool& consumers) {
    glass.SetBackdropBlur(dock_look::StartBlur());
    glass.SetBackdropHidden(!dock_look::StartBlurred());
    glass.DrawPlate([](ID2D1DeviceContext*) {});
    glass.Show();
    Pump(220);
    double contrast = Contrast(RECT{200, 200, 700, 330});
    if (radius == 2) {
        weak = contrast;
        // Keep the displayed brush alive while more variants than the cache can retain are created.
        auto live = wc::Compositor::Instance().HostBackdrop();
        bool brushes = bool(live);
        for (int value = 0; value <= 40; ++value)
            brushes = bool(wc::VividBackdrop(live.Get(), float(value), 1.f)) && brushes;
        size_t retained = wc::BackdropFactoryCount();
        wc::ClearBackdropFactories();
        Pump(220);
        double after = Contrast(RECT{200, 200, 700, 330});
        bool valid = brushes && retained <= 8 && wc::BackdropFactoryCount() == 0 &&
                     contrast > 1 && std::abs(after - contrast) < contrast * .05;
        Json cache = Json::Object();
        cache.Set("variantsCreated", Json::Of(41.0));
        cache.Set("factoriesRetained", Json::Of(double(retained)));
        cache.Set("displayedBrushAfterEvictionAndClear", Json::Of(valid));
        cache.Set("contrastAfter", Json::Of(after));
        materials.Push(std::move(cache));
        passed = valid && passed;
    }
    if (radius == 40)
        strong = contrast;
    std::wstring name = L"material-blur-" + std::to_wstring(radius) + L".png";
    passed = SaveProbeScreen(DataFolder() + L"\\" + name) && consumers && passed;
    Json row = Json::Object();
    row.Set("radius", Json::Of(double(radius)));
    row.Set("consumersPassed", Json::Of(consumers));
    row.Set("contrast", Json::Of(contrast));
    materials.Push(std::move(row));
}

static void CheckFieldRadius(Json& original, bool& passed, Json& materials) {
    // A real composition surface above a known contrast field. Positive slider values must differ on screen.
    Surface field(L"One TaskBar material field", true);
    Surface glass(L"One TaskBar material check", true, true);
    field.Place(100, 100, 800, 400);
    field.Draw([](ID2D1DeviceContext* context) {
        for (int x = 0; x < 800; x += 100) {
            Com<ID2D1SolidColorBrush> brush;
            float shade = (x / 100) % 2 ? 1.f : 0.f;
            context->CreateSolidColorBrush(D2D1::ColorF(shade, shade, shade, 1.f), brush.Put());
            context->FillRectangle(D2D1::RectF(float(x), 0, float(x + 100), 400), brush.Get());
        }
    });
    field.Show();
    glass.Place(150, 150, 600, 250);
    glass.SetGlassShape(D2D1::RectF(0, 0, 600 / glass.Scale(), 250 / glass.Scale()), 20);
    double weak = -1, strong = -1;
    for (int radius : {0, 2, 16, 40}) {
        Json fixture = original;
        fixture.Set("DockMaterialCustom", Json::Of(true));
        fixture.Set("StartMaterialCustom", Json::Of(true));
        fixture.Set("DockMaterialBlur", Json::Of(double(radius)));
        fixture.Set("StartMaterialBlur", Json::Of(double(radius)));
        passed = data::Save(L"settings.json", fixture) && passed;
        style::Reload();
        bool consumers = dock_look::Blur() == radius && dock_look::StartBlur() == radius &&
                         dock_look::Blurred() == (radius != 0) && dock_look::StartBlurred() == (radius != 0);
        CheckContrastCache(passed, materials, glass, weak, strong, radius, consumers);
    }
    passed = weak > 1 && strong >= 0 && strong < weak * .95 && passed;
}

bool ProbeWindow() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original;
    if (!data::Load(L"settings.json", original))
        return false;
    bool passed = true;
    Json pictures = Json::Array(), materials = Json::Array(), controls = Json::Array(), navigation = Json::Array();
    if (check_part::Rest()) {
        CheckPageScroll(original, passed, controls, navigation, pictures);
    }
    if (check_part::Screen()) {
        CheckFieldRadius(original, passed, materials);
    }
    passed = data::Save(L"settings.json", original) && passed;
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("version", Json::Of(update::Detail()));
    report.Set("effectiveUiVersion", Json::Of(double(style::Version())));
    report.Set("pictures", std::move(pictures));
    report.Set("materials", std::move(materials));
    report.Set("controls", std::move(controls));
    report.Set("navigation", std::move(navigation));
    std::ofstream(std::filesystem::path(DataFolder()) / L"settings-window.json", std::ios::binary) << report.Serialize();
    return passed;
}
}
