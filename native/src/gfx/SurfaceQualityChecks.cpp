#include "gfx/Surface.h"
#include "core/Json.h"
#include "core/Log.h"
#include "PanelProbe.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

namespace otb {
namespace {
void Present() {
    ULONGLONG end = GetTickCount64() + 180;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        Sleep(6);
    }
    DwmFlush();
}
unsigned Coverage(const std::wstring& file, int corner) {
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICFormatConverter> converter;
    auto* wic = Graphics::Instance().Wic();
    UINT w = 0, h = 0;
    if (FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.Put())) ||
        FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(frame->GetSize(&w, &h)) || w < 2 || h < 2 ||
        FAILED(wic->CreateFormatConverter(converter.Put())) || FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
        WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut))) return 0;
    std::vector<BYTE> data(size_t(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, UINT(data.size()), data.data()))) return 0;
    int background = data[2], face = data[(size_t(h / 2) * w + w / 2) * 4 + 2];
    int low = std::min(background, face) + 6, high = std::max(background, face) - 6;
    unsigned partial = 0;
    for (int y = 0; y < std::min<int>(corner, h); ++y)
        for (int x = 0; x < std::min<int>(corner, w); ++x) {
            int r = data[(size_t(y) * w + x) * 4 + 2];
            partial += r > low && r < high;
        }
    return partial;
}
}

bool Surface::CheckQuality() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array(), samples = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    HWND foreground = GetForegroundWindow();
    Surface ground(L"One TaskBar edge test background", false, false);
    ground.Place(220, 120, 700, 400);
    ground.Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(0x12202B)); });
    ground.Show();
    {
        Surface card(L"One TaskBar compositor edge quality", false, true);
        card.SetBackdropHidden(true);
        auto visual = card.root.As<wc::C::IVisual>();
        wc::C::CompositionBorderMode mode{};
        record(L"Shared visual tree defaults to soft clip and bitmap borders", SUCCEEDED(visual->get_BorderMode(&mode)) && mode == wc::C::CompositionBorderMode_Soft);
        for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
            card.SetZoom(scale / (GetDpiForWindow(card.window) / 96.f));
            card.Place(250, 160, int(std::ceil(160 * scale)), int(std::ceil(110 * scale)));
            D2D1_RECT_F bounds = D2D1::RectF(.5f, .5f, 159.5f, 109.5f);
            card.SetGlassShape(bounds, 28, false);
            auto backdrop = card.backdrop.As<wc::C::IVisual>();
            Com<wc::C::ICompositionClip> rounded, squircle, again;
            backdrop->get_Clip(rounded.Put());
            card.SetGlassShape(bounds, 28, true);
            backdrop->get_Clip(squircle.Put());
            card.SetGlassShape(bounds, 28, true);
            backdrop->get_Clip(again.Put());
            record(L"Shape cache distinguishes round and squircle at unchanged bounds", rounded && squircle && rounded.Get() != squircle.Get());
            record(L"Unchanged glass shape reuses its clip", squircle.Get() == again.Get());
            Com<ID2D1RoundedRectangleGeometry> outline;
            Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bounds, 28, 28), outline.Put());
            card.SetContentClip(outline.Get());
            bool raster = false;
            Json state = Json::Object();
            card.Draw([&](ID2D1DeviceContext* context) {
                float x = 0, y = 0;
                context->GetDpi(&x, &y);
                D2D1_MATRIX_3X2_F transform;
                context->GetTransform(&transform);
                state.Set("dpiX", Json::Of(double(x)));
                state.Set("dpiY", Json::Of(double(y)));
                state.Set("antialias", Json::Of(double(context->GetAntialiasMode())));
                state.Set("textAntialias", Json::Of(double(context->GetTextAntialiasMode())));
                state.Set("matrixScale", Json::Of(double(transform._11)));
                raster = x == 96 && y == 96 && context->GetAntialiasMode() == D2D1_ANTIALIAS_MODE_PER_PRIMITIVE &&
                         (context->GetTextAntialiasMode() == D2D1_TEXT_ANTIALIAS_MODE_DEFAULT || context->GetTextAntialiasMode() == D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE) && std::abs(transform._11 - scale) < .01f;
                context->Clear(D2D1::ColorF(0xF8FAFC));
            });
            record(L"Atlas paint establishes DPI, shape/text antialiasing and one scale", raster);
            card.Show();
            std::wstring prefix = DataFolder() + L"\\edge-" + std::to_wstring(int(scale * 100));
            visual->put_BorderMode(wc::C::CompositionBorderMode_Hard);
            Present();
            bool hardSaved = SaveProbeWindow(card.window, prefix + L"-hard.png");
            unsigned hard = hardSaved ? Coverage(prefix + L"-hard.png", int(30 * scale)) : 0;
            visual->put_BorderMode(wc::C::CompositionBorderMode_Soft);
            Present();
            bool saved = SaveProbeWindow(card.window, prefix + L"-soft.png");
            unsigned soft = saved ? Coverage(prefix + L"-soft.png", int(30 * scale)) : 0;
            record(L"Actual compositor corner contains antialiased coverage pixels", saved && soft >= 3);
            Json sample = Json::Object();
            sample.Set("raster", std::move(state));
            sample.Set("scale", Json::Of(double(scale)));
            sample.Set("hardCoveragePixels", Json::Of(double(hard)));
            sample.Set("softCoveragePixels", Json::Of(double(soft)));
            samples.Push(std::move(sample));
        }
    }
    ground.Hide();
    record(L"Rendering fixture preserves foreground", foreground == GetForegroundWindow());
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("samples", std::move(samples));
    report.Set("scope", Json::Of(std::wstring(L"Actual compositor clips and raster state with owned solid backdrop at100/125/150/200 percent; no global input or system DPI change")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"render-quality.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
