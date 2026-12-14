#include "desktop/WidgetTiles.h"
#include "gfx/Surface.h"
#include "ui/IconShape.h"
#include "ui/Draw.h"
#include "shell/PackageLogo.h"
#include "core/Json.h"
#include "core/Log.h"
#include "PanelProbe.h"

#include <filesystem>
#include <fstream>
#include <vector>

namespace otb {
void WidgetTile::CaptureBudsScenes(bool& passed, auto& scenes) {
    Surface window(L"One TaskBar Buds widget checks", false);
    window.Place(650, 350, 760, 320);
    window.Draw([&](ID2D1DeviceContext* draw) {
        draw->Clear(D2D1::ColorF(.16f, .18f, .21f));
        if (scenes[0])
            draw->DrawBitmap(scenes[0].Get(), D2D1::RectF(20, 75, 400, 251), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        if (scenes[1])
            draw->DrawBitmap(scenes[1].Get(), D2D1::RectF(420, 75, 735, 227), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        draw::Label(draw, L"Buds model in both battery widgets", 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                    D2D1::RectF(20, 10, 735, 55), D2D1::ColorF(1, 1, 1), false);
    });
    window.Show();
    auto end = GetTickCount64() + 180;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        Sleep(4);
    }
    passed = SaveProbeScreen(DataFolder() + L"\\native-buds-widgets.png") && passed;
    window.Hide();
}

Com<ID2D1Bitmap> WidgetTile::ReadBudsImage(auto& context, auto& tile, std::wstring& model, int& width, int& height,
    auto& scheme, const wchar_t*& name) {
    model = name;
    Com<ID2D1Bitmap1> image;
    if (!context || FAILED(context->CreateBitmap(D2D1::SizeU(width, height), nullptr, 0,
            D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), image.Put())))
        return Com<ID2D1Bitmap>();
    context->SetTarget(image.Get());
    context->SetDpi(96, 96);
    context->BeginDraw();
    context->Clear(scheme.surface);
    SYSTEMTIME now{};
    GetLocalTime(&now);
    tile.Draw(context.Get(), scheme, now);
    HRESULT done = context->EndDraw();
    context->SetTarget(nullptr);
    return SUCCEEDED(done) ? image.As<ID2D1Bitmap>() : Com<ID2D1Bitmap>();
}

void WidgetTile::CheckBudsGauges(bool& installed, auto& context, bool& passed, auto& cases, auto& scenes,
    const wchar_t*& family) {
    WidgetTile tile;
    tile.family = family;
    tile.columns = tile.family == L"gauges" ? 2 : 4;
    tile.rows = tile.family == L"gauges" ? 1 : 2;
    tile.pcReader = [] { return 95; };
    std::wstring model;
    tile.deviceReader = [&] { return std::vector<DeviceLevel>{{model, "headphones", true, 99}}; };
    int width = int(tile.Width()), height = int(tile.Height());
    auto scheme = TileScheme::Plain(true);
    auto render = [&](const wchar_t* name) {
        return ReadBudsImage(context, tile, model, width, height, scheme, name);
    };
    auto buds = render(L"갤럭시 버즈3 프로"), generic = render(L"Generic headset");
    auto a = iconshape::ReadBack(buds.Get(), width), b = iconshape::ReadBack(generic.Get(), width);
    std::vector<BYTE> first(size_t(width) * width * 4), second(first.size());
    bool read = a && b && SUCCEEDED(a->CopyPixels(nullptr, width * 4, UINT(first.size()), first.data())) &&
                SUCCEEDED(b->CopyPixels(nullptr, width * 4, UINT(second.size()), second.data()));
    int difference = 0, yOffset = (width - height) / 2;
    RECT icon = tile.family == L"gauges" ? RECT{126, 24, 160, 56} : RECT{20, 100, 49, 132};
    if (read) {
        for (int y = icon.top; y < icon.bottom; ++y)
            for (int x = icon.left; x < icon.right; ++x) {
                size_t at = (size_t(y + yOffset) * width + x) * 4;
                if (abs(int(first[at]) - int(second[at])) > 8 || abs(int(first[at + 1]) - int(second[at + 1])) > 8 ||
                    abs(int(first[at + 2]) - int(second[at + 2])) > 8)
                    ++difference;
            }
    }
    bool ok = read && (installed ? difference > 5 : difference == 0);
    Json test = Json::Object();
    test.Set("family", Json::Of(std::wstring(family)));
    test.Set("iconPixelsDifferent", Json::Of(double(difference)));
    test.Set("passed", Json::Of(ok));
    cases.Push(std::move(test));
    passed = ok && passed;
    scenes.push_back(std::move(buds));
}

bool WidgetTile::CheckBuds() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    bool installed = !PackageFolder(L"SAMSUNGELECTRONICSCO.LTD.GalaxyBuds_3c1yjt4zspk6g").empty();
    Com<ID2D1DeviceContext> context;
    Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, context.Put());
    bool passed = bool(context);
    Json cases = Json::Array();
    std::vector<Com<ID2D1Bitmap>> scenes;
    for (const wchar_t* family : {L"gauges", L"power-list"}) {
        CheckBudsGauges(installed, context, passed, cases, scenes, family);
    }
    {
        CaptureBudsScenes(passed, scenes);
    }
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("installedArtworkAvailable", Json::Of(installed));
    report.Set("cases", std::move(cases));
    report.Set("scope", Json::Of(std::wstring(L"Actual WidgetTile rendering with isolated PC/device readers; icon patch compared to generic headset; no hardware changes")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"buds-widgets.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
