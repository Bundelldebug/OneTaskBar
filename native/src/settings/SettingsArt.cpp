#include "settings/SettingsArt.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "system/SoftwareUpdate.h"

#include <algorithm>
#include <map>
#include <string_view>

#include "settings/SettingsPaint.h"
#include "ui/BatteryPill.h"
#include "ui/Draw.h"
#include "ui/Fluid.h"
#include "ui/Glyphs.h"
#include "ui/Text.h"

namespace otb::settings {

namespace {

ULONGLONG chargeStarted = 0;

D2D1_COLOR_F Hex(UINT32 argb) { return Rgb(argb & 0xFFFFFF, float(argb >> 24) / 255.f); }

D2D1_RECT_F Box(float x, float y, float width, float height) { return D2D1::RectF(x, y, x + width, y + height); }

// A soft lamp inside the rounded `box`: `color` at (u, v) of the box fading out over radii .75 and .6 of it.
void Lamp(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float u, float v, D2D1_COLOR_F color) {
    D2D1_COLOR_F clear = color;
    clear.a = 0;
    D2D1_GRADIENT_STOP stops[] = {{0, color}, {1, clear}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    if (!(collection = gradient::Stops(context, stops, 2))) return;
    float w = box.right - box.left, h = box.bottom - box.top;
    if (FAILED(context->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(box.left + u * w, box.top + v * h), D2D1::Point2F(0, 0), .75f * w, .6f * h),
            collection.Get(), brush.Put())))
        return;
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

}  // namespace

static void DrawVersionCard(ID2D1DeviceContext*& context, bool& fluidUi, bool& glass, bool& modern,
    D2D1_MATRIX_3X2_F& before) {
    D2D1_COLOR_F card = Hex(fluidUi ? 0x66000000 | colour::kArtFluidGlass : glass ? 0x58000000 | colour::kArtGlass : 0x74000000 | colour::kArtClassic);
    D2D1_COLOR_F rim = fluidUi ? fluid::Pale(176) : Hex(0x78000000 | colour::kWhite);
    float rimWidth = fluidUi ? .9f : .7f;
    auto piece = [&](const D2D1_RECT_F& box, float radius) {
        Fill(context, box, radius, card);
        if (!glass) return;
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(rim, brush.Put());
        context->DrawRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get(), rimWidth);
    };
    float round = fluidUi ? 12.f : 12.f;
    for (float x : {9.f, 69.f}) {
        piece(Box(x, 11, 52, 24), round);
        Disc(context, x + 12, 23, 8, Rgb(colour::kControlWhite));
        Fill(context, Box(x + 25, 20, 18, 3), 1.5f, Hex(0xDA000000 | colour::kWhite));
    }
    piece(Box(9, 41, 112, 25), 12);
    for (int i = 0; i < 4; ++i) Disc(context, 25 + float(i) * 27, 53.5f, 7.5f, Hex(0x70000000 | colour::kWhite));
    for (int i = 0; i < 2; ++i) {
        float top = 72 + float(i) * 21;
        piece(Box(9, top, modern ? 88.f : 112.f, 16), 8);
        Fill(context, Box(9, top, i == 0 ? 58.f : 31.f, 16), 8, Rgb(colour::kControlWhite));
        if (modern) Disc(context, 113, top + 8, 8, Hex(0x90000000 | colour::kWhite));
        else Disc(context, 110, top + 8, 5, Hex(0x90000000 | colour::kWhite));
    }
    piece(Box(9, 114, 112, 9), 4.5f);
    if (fluidUi) {
        D2D1_RECT_F tag = Box(80, 2, 46, 13);
        Fill(context, tag, 6.5f, Rgb(update::Beta() ? colour::kGlowOrange : colour::kSettingsDarkAccent));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Rgb(colour::kWhite), brush.Put());
        Text::Draw(context, update::Beta() ? L"BETA" : L"10.0", Text::Format(8.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center), tag, brush.Get());
    }
    context->SetTransform(before);
}

void VersionPreview(ID2D1DeviceContext* context, int version, const D2D1_RECT_F& at) {
    if (!context) return;
    bool glass = version >= 95, modern = version >= 90, fluidUi = version >= 100;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Translation(at.left, at.top) * before);
    Fill(context, Box(0, 0, 130, 132), 16, Rgb(glass ? colour::kArtGlassGround : colour::kArtClassicGround));
    if (glass) {
        D2D1_RECT_F glow = Box(4, 4, 122, 124);
        D2D1_COLOR_F light = fluid::Glow(255);
        if (fluidUi) Gradient(context, glow, 13, D2D1::Point2F(34, 4), D2D1::Point2F(96, 128), Rgb(colour::kArtViolet), light.a > 0 ? light : Rgb(colour::kArtSlate));
        else Gradient(context, glow, 13, D2D1::Point2F(4, 4), D2D1::Point2F(126, 90), Rgb(colour::kArtTeal), Rgb(colour::kArtCornflower));
        if (fluidUi) {
            Lamp(context, glow, 13, .15f, .04f, D2D1::ColorF(colour::kWhite, 150 / 255.f));
            Lamp(context, glow, 13, .92f, 1, fluid::Glow(190));
        }
    }
    DrawVersionCard(context, fluidUi, glass, modern, before);
}

void DesktopStylePreview(ID2D1DeviceContext* context, int style, const D2D1_RECT_F& at) {
    if (!context) return;
    const float w = 190, h = 112;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale((at.right - at.left) / w, (at.bottom - at.top) / h) *
                          D2D1::Matrix3x2F::Translation(at.left, at.top) * before);
    Gradient(context, Box(0, 0, w, h), 11, D2D1::Point2F(0, 0), D2D1::Point2F(w, h), Rgb(colour::kArtWallTop), Rgb(colour::kArtWallBottom));
    Fill(context, Box(46, style <= 0 ? 16.f : 24.f, 98, 52), 7, Hex(0xD9000000 | colour::kWhite));
    const D2D1_COLOR_F apps[] = {Rgb(colour::kArtAppOrange), Rgb(colour::kArtAppGreen), Rgb(colour::kArtAppViolet), Rgb(colour::kArtAppAmber)};
    if (style == 2) {
        Fill(context, Box(0, h - 13, w, 13), 0, Hex(0x59000000 | colour::kWhite));
        Fill(context, Box(w / 2 - 42, h - 10, 28, 7), 3.5f, Hex(0xCC000000 | colour::kWhite));
        for (int i = 0; i < 4; ++i) Fill(context, Box(w / 2 - 8 + float(i) * 11, h - 10, 7, 7), 2, apps[i]);
        for (int i = 0; i < 3; ++i) Fill(context, Box(w - 28 + float(i) * 8, h - 8, 3, 3), 1.5f, Hex(0xE6000000 | colour::kWhite));
        Fill(context, Box(5, 3, 26, 3), 1.5f, Hex(0xE6000000 | colour::kWhite));
        Fill(context, Box(w - 44, 2, 39, 5), 2.5f, Hex(0xB3000000 | colour::kWhite));
    } else {
        Fill(context, Box(w / 2 - 52, h - 20, 104, 16), 4, Hex(0xCC000000 | colour::kArtField));
        Disc(context, w / 2 - 41, h - 12, 4, Rgb(colour::kArtHome));
        for (int i = 0; i < 4; ++i) Fill(context, Box(w / 2 - 30 + float(i) * 13, h - 16, 8, 8), 2.5f, apps[i]);
        Fill(context, Box(w - 42, h - 16, 30, 8), 4, Hex(0x99000000 | colour::kWhite));
    }
    if (style < 0) {
        for (float y : {24.f, 36.f, 48.f}) Fill(context, Box(58, y, 74, 4), 2, Hex(0xB3000000 | colour::kWhite));
        Disc(context, 89, 26, 5, Rgb(colour::kAccent));
        Disc(context, 73, 38, 5, Rgb(colour::kAccent));
        Disc(context, 113, 50, 5, Rgb(colour::kAccent));
    }
    if (style == 1) Fill(context, Box(w / 2 - 26, 5, 52, 13), 6.5f, Rgb(colour::kWidgetDark));
    context->SetTransform(before);
}

void ChargePreviewStart() { chargeStarted = GetTickCount64(); }

bool ChargePreviewRunning() { return chargeStarted && GetTickCount64() - chargeStarted < 3900; }

void ChargePreview(ID2D1DeviceContext* context, float x, float middle) {
    if (!context) return;
    bool connected = false;
    int level = BatteryLevel(connected);
    if (level < 0) level = 72;
    BatteryCharge charge;
    bool running = chargeStarted && ChargeAt(double(GetTickCount64() - chargeStarted) / 1000, charge);
    // The capsule here grows from 56 to 90, to the right, keeping its left edge.
    float width = 56 + (running ? 34 * charge.morph : 0);
    charge.morph = 0;
    DrawBatteryPill(context, D2D1::RectF(x, middle - 12, x + width, middle + 12), level, running, running ? &charge : nullptr);
}

namespace {
std::map<std::wstring, Com<ID2D1Bitmap>>& PictureCache() {
    static std::map<std::wstring, Com<ID2D1Bitmap>> cache;
    return cache;
}
ID2D1Device*& PictureOwner() {
    static ID2D1Device* owner = nullptr;
    return owner;
}
}  // namespace

void ReleaseArt() {
    PictureCache().clear();
    PictureOwner() = nullptr;
}

void Picture(ID2D1DeviceContext* context, const std::wstring& path, const D2D1_RECT_F& box, float radius) {
    if (!context) return;
    auto& cache = PictureCache();
    auto& owner = PictureOwner();
    ID2D1Device* device = Graphics::Instance().D2D();
    if (owner != device) {
        cache.clear();
        owner = device;
    }
    auto found = cache.find(path);
    if (found == cache.end()) {
        if (cache.size() >= 4) cache.clear();
        found = cache.emplace(path, Com<ID2D1Bitmap>()).first;
        auto* wic = Graphics::Instance().Wic();
        Com<IWICBitmapDecoder> decoder;
        Com<IWICBitmapFrameDecode> frame;
        Com<IWICBitmapScaler> scaler;
        Com<IWICFormatConverter> converter;
        UINT w = 0, h = 0;
        if (SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) &&
            SUCCEEDED(decoder->GetFrame(0, frame.Put())) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h &&
            SUCCEEDED(wic->CreateBitmapScaler(scaler.Put())) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), std::min(w, 600u), std::max(1u, UINT(double(std::min(w, 600u)) * h / w)),
                                         WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(wic->CreateFormatConverter(converter.Put())) &&
            SUCCEEDED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                            WICBitmapPaletteTypeCustom))) {
            Com<ID2D1Bitmap1> bitmap;
            if (SUCCEEDED(context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, bitmap.Put())))
                found->second = bitmap.As<ID2D1Bitmap>();
        }
    }
    if (found->second) draw::Cover(context, found->second.Get(), box, radius);
}

D2D1_COLOR_F WallpaperAccent() { return fluid::WallpaperLight(); }

}  // namespace otb::settings
