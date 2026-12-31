#include "gfx/Surface.h"
#include "core/Json.h"
#include "core/Log.h"
#include "PanelProbe.h"
#include "gfx/ProbeScreen.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

namespace otb {
namespace {
bool FixtureHasForeground() {
    DWORD process=0;
    const HWND front=GetForegroundWindow();
    return front && GetWindowThreadProcessId(front,&process) && process==GetCurrentProcessId();
}
void Present(bool& stoleFocus) {
    ULONGLONG end = GetTickCount64() + 180;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        stoleFocus |= FixtureHasForeground();
        Sleep(6);
    }
    DwmFlush();
    stoleFocus |= FixtureHasForeground();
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

void Surface::CheckCardColor(auto& record, bool& stoleFocus, auto& card) {
    const int width = card.pixelWidth, height = card.pixelHeight;
    const HWND retained = card.window;
    const float scale = card.Scale();
    auto paint = [&] {
        card.Place(250, 160, width, height);
        card.SetContentClip(nullptr);
        card.SetPlateOpacity(1);
        card.SetContentMotion(1, 1, .5f, .5f, 0);
        card.DrawPlate([](auto* context) { context->Clear(D2D1::ColorF(0x1953C0)); });
        card.Draw([](auto* context) {
            Com<ID2D1SolidColorBrush> brush;
            context->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFF), brush.Put());
            if (brush) context->FillRectangle(D2D1::RectF(60, 30, 110, 80), brush.Get());
        });
        card.Show();
        Present(stoleFocus);
    };
    auto colour = [&](float x, float y) {
        RECT box{};
        GetWindowRect(card.window, &box);
        HDC screen = probe_screen::Read();
        const auto pixel = GetPixel(screen, box.left + int(x * scale), box.top + int(y * scale));
        ReleaseDC(nullptr, screen);
        return pixel;
    };
    paint();
    const auto plate = colour(25, 55), content = colour(80, 55);
    record(L"Visible drawings cannot be discarded", !card.ReleaseHiddenDrawing() && card.pixelWidth == width && card.pixelHeight == height);
    record(L"Before retirement both compositor layers actually present", plate != CLR_INVALID && content != CLR_INVALID && plate != content);
    record(L"Before-retirement scene captured", SaveProbeWindow(card.window, DataFolder() + L"\\buffers-before.png"));
    card.Hide();
    record(L"Hidden transient releases backing buffers while keeping its window", card.ReleaseHiddenDrawing() && card.pixelWidth == 0 && card.pixelHeight == 0 && IsWindow(retained));
    record(L"Repeated retirement is harmless", card.ReleaseHiddenDrawing());
    paint();
    record(L"Same-place reopening restores plate and content pixels", card.window == retained && card.pixelWidth == width && card.pixelHeight == height && colour(25, 55) == plate && colour(80, 55) == content);
    record(L"Restored scene captured", SaveProbeWindow(card.window, DataFolder() + L"\\buffers-restored.png"));
}

void Surface::CheckSurfaceDpi(auto& samples, auto& record, bool& stoleFocus, auto& card, auto& visual, float& scale) {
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
    Present(stoleFocus);
    bool hardSaved = SaveProbeWindow(card.window, prefix + L"-hard.png");
    unsigned hard = hardSaved ? Coverage(prefix + L"-hard.png", int(30 * scale)) : 0;
    visual->put_BorderMode(wc::C::CompositionBorderMode_Soft);
    Present(stoleFocus);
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

void Surface::CheckNativePane(auto& record, const float& scale, auto& pane, const float& radius) {
    auto rootVisual = pane.root.template As<wc::C::IVisual>();
    auto backdropVisual = pane.backdrop.template As<wc::C::IVisual>();
    auto inkVisual = pane.inkViewport.template As<wc::C::IVisual>();
    Com<wc::C::ICompositionClip> rootClip, backdropClip, inkClip;
    rootVisual->get_Clip(rootClip.Put());
    backdropVisual->get_Clip(backdropClip.Put());
    if (inkVisual) inkVisual->get_Clip(inkClip.Put());
    record(L"Live backdrop and ink use the same contour without clipping the backdrop's parent",
           !rootClip && backdropClip && backdropClip.Get() == inkClip.Get());
    HRGN native = CreateRectRgn(0, 0, 0, 0);
    bool fringePasses = false;
    if (native && GetWindowRgn(pane.window, native) != ERROR) {
        for (int yy = 0; yy < int(radius * scale) && !fringePasses; ++yy) {
            for (int xx = 0; xx < int(radius * scale) && !fringePasses; ++xx) {
                if (!PtInRegion(native, xx, yy)) continue;
                POINT at{xx, yy};
                ClientToScreen(pane.window, &at);
                if (!pane.ElasticContains(at))
                    fringePasses = SendMessageW(pane.window, WM_NCHITTEST, 0, MAKELPARAM(at.x, at.y)) == HTTRANSPARENT;
            }
        }
    }
    if (native) DeleteObject(native);
    POINT inside{pane.pixelWidth / 2, pane.pixelHeight / 2};
    ClientToScreen(pane.window, &inside);
    record(L"The retained AA fringe is click-through without changing the pane's hit interior",
           fringePasses && SendMessageW(pane.window, WM_NCHITTEST, 0, MAKELPARAM(inside.x, inside.y)) == HTCLIENT);

    // Exercise the moving viewport, not just a paint call on a static bitmap.
    const float width = pane.pixelWidth / scale, height = pane.pixelHeight / scale;
    pane.ElasticPose(.75f, .35f, width * .91f, height * .84f, width, height, radius);
}

void Surface::CheckSharedBounds(auto& samples, auto& record, bool& stoleFocus, auto& card) {
    card.SetBackdropHidden(true);
    auto visual = card.root.template As<wc::C::IVisual>();
    wc::C::CompositionBorderMode mode{};
    record(L"Shared visual tree defaults to soft clip and bitmap borders", SUCCEEDED(visual->get_BorderMode(&mode)) && mode == wc::C::CompositionBorderMode_Soft);
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
        card.SetZoom(scale / (GetDpiForWindow(card.window) / 96.f));
        card.Place(250, 160, int(std::ceil(160 * scale)), int(std::ceil(110 * scale)));
        D2D1_RECT_F bounds = D2D1::RectF(.5f, .5f, 159.5f, 109.5f);
        card.SetGlassShape(bounds, 28, false);
        auto backdrop = card.backdrop.template As<wc::C::IVisual>();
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
        CheckSurfaceDpi(samples, record, stoleFocus, card, visual, scale);
    }
}

bool Surface::CheckForegroundIsolation(bool& passed, auto& checks, auto& samples, auto& record, bool& stoleFocus) {
    // Other applications can receive foreground while this check runs; the fixture itself must never take it.
    record(L"Rendering fixture never takes foreground", !stoleFocus && !FixtureHasForeground());
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("samples", std::move(samples));
    report.Set("scope", Json::Of(std::wstring(L"Actual compositor raster state and upper pane viewport on owned backgrounds, at 100/125/150/175/200 percent; no global input or system DPI change")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"render-quality.json", std::ios::binary) << report.Serialize();
    return passed;
}

void Surface::CheckRoundedViewport(auto& samples, auto& record, const float& scale, auto& pane, auto& oldCoverage,
    auto& softCoverage) {
    pane.Hide();
    RECT gone{};
    record(L"Rounded viewport retires without a visible backing rectangle", !pane.VisibleFootprint(gone));

    Json sample = Json::Object();
    sample.Set("scale", Json::Of(double(scale)));
    sample.Set("upperLegacyCoveragePixels", Json::Of(double(oldCoverage)));
    sample.Set("upperSmoothCoveragePixels", Json::Of(double(softCoverage)));
    samples.Push(std::move(sample));
}

void Surface::CheckSurfaceRadius(auto& pane, const D2D1_RECT_F& bounds, const float& radius) {
    Com<ID2D1RoundedRectangleGeometry> oldOutline;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bounds, radius, radius), oldOutline.Put());
    pane.SetContentClip(oldOutline.Get());
    pane.SetGlassShape(bounds, radius);
    pane.SetInputArea(bounds, radius);
    pane.Draw([](auto* context) { context->Clear(D2D1::ColorF(0xE2EEF8)); });
    pane.Show();
}

void Surface::CheckPaneBounds(bool& stoleFocus, auto& pane, const D2D1_RECT_F& bounds, const float& radius) {
    pane.SetSmoothViewport(true);
    pane.SetContentClip(nullptr);
    pane.SetGlassShape(bounds, radius);
    pane.SetInputArea(bounds, radius);
    Present(stoleFocus);
}

void Surface::ExerciseSurfaceScale(auto& samples, auto& record, bool& stoleFocus, const float& scale) {
    // Drive the same viewport path as an upper pill/status panel using an owned window.
    Surface pane(L"One TaskBar upper viewport edge", false, true);
    pane.SetZoom(scale / (GetDpiForWindow(pane.window) / 96.f));
    pane.Place(260, 170, int(std::ceil(160 * scale)), int(std::ceil(100 * scale)));
    pane.SetBackdropHidden(true);
    const D2D1_RECT_F bounds{.25f, .5f, 159.5f, 99.25f};
    constexpr float radius = 26;
    const RECT crop{0, 0, pane.pixelWidth, pane.pixelHeight};
    const std::wstring prefix = DataFolder() + L"\\upper-edge-" + std::to_wstring(int(scale * 100));
    CheckSurfaceRadius(pane, bounds, radius);
    Present(stoleFocus);
    const bool oldSaved = SaveProbePart(pane.window, crop, prefix + L"-old.png");
    const unsigned oldCoverage = oldSaved ? Coverage(prefix + L"-old.png", int(30 * scale)) : 0;

    CheckPaneBounds(stoleFocus, pane, bounds, radius);
    const bool saved = SaveProbePart(pane.window, crop, prefix + L"-smooth.png");
    const unsigned softCoverage = saved ? Coverage(prefix + L"-smooth.png", int(30 * scale)) : 0;
    record(L"Upper pane keeps antialiased corner coverage at fractional DPI", oldSaved && saved && softCoverage >= 3 &&
           softCoverage >= oldCoverage);
    CheckNativePane(record, scale, pane, radius);
    Present(stoleFocus);
    record(L"Intermediate elastic window keeps a soft clipped edge",
           SaveProbePart(pane.window, crop, prefix + L"-spring.png") &&
           Coverage(prefix + L"-spring.png", int(32 * scale)) >= 3);
    CheckRoundedViewport(samples, record, scale, pane, oldCoverage, softCoverage);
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
    bool stoleFocus=false;
    Surface ground(L"One TaskBar edge test background", false, false);
    ground.Place(220, 120, 700, 400);
    ground.Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(0x12202B)); });
    ground.Show();
    {
        Surface card(L"One TaskBar compositor edge quality", false, true);
        CheckSharedBounds(samples, record, stoleFocus, card);
        CheckCardColor(record, stoleFocus, card);
    }
    for (const float scale : {1.5f, 1.75f, 2.f}) {
        ExerciseSurfaceScale(samples, record, stoleFocus, scale);
    }
    ground.Hide();
    return CheckForegroundIsolation(passed, checks, samples, record, stoleFocus);
}
}  // namespace otb
