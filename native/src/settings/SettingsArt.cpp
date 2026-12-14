#include "settings/SettingsArt.h"

#include <algorithm>
#include <map>
#include <string_view>

#include "settings/SettingsPaint.h"
#include "ui/BatteryPill.h"
#include "ui/Draw.h"
#include "ui/Fluid.h"
#include "ui/FluidLook.h"
#include "ui/Text.h"

namespace otb::settings {

namespace {

ULONGLONG chargeStarted = 0;

D2D1_COLOR_F Hex(UINT32 argb) { return Rgb(argb & 0xFFFFFF, float(argb >> 24) / 255.f); }

D2D1_RECT_F Box(float x, float y, float width, float height) { return D2D1::RectF(x, y, x + width, y + height); }

}  // namespace

// Explanatory diagrams, not controls. All geometry is local and uses the active settings palette.
void SectionPreview(ID2D1DeviceContext* c, const char* icon, const D2D1_RECT_F& b, const Palette& p) {
    if (!c || !icon) return;
    const std::string_view id(icon);
    const float x=b.left, y=b.top;
    auto bar=[&](float dx,float dy,float w,float h,D2D1_COLOR_F color) {
        Fill(c, Box(x+dx,y+dy,w,h),std::min(5.f,h/2),color);
    };
    Fill(c,b,10,p.card);
    Stroke(c,b,10,p.stroke,1);
    if (id=="desktops" || id=="apps") {
        bar(8,6,64,4,p.accent); bar(11,14,26,14,p.stroke); bar(40,14,27,14,p.stroke); bar(26,32,28,3,p.muted);
    } else if (id=="notification") {
        for(int i=0;i<2;i++){bar(8,5+i*15,64,12,p.surface); Disc(c,x+16,y+11+i*15,3,i?p.muted:p.accent);bar(23,10+i*15,i?27:39,2,p.muted);}
    } else if (id=="play" || id=="music") {
        bar(8,7,21,21,p.accentLight); bar(35,9,34,4,p.muted); bar(35,17,23,3,p.stroke); bar(8,32,64,3,p.stroke); bar(8,32,39,3,p.accent);
    } else if (id=="battery") {
        Stroke(c,Box(x+13,y+9,50,22),6,p.muted,1.5f);bar(65,15,3,9,p.muted);bar(17,13,32,14,p.accent);
    } else if (id=="photo" || id=="motion") {
        bar(9,9,23,20,p.stroke);bar(26,11,23,20,p.accentLight);bar(44,13,26,20,p.accent);
    } else {
        for(int i=0;i<2;i++){bar(10,10+i*15,26,3,p.muted);bar(48,6+i*15,21,11,i?p.off:p.accent);Disc(c,x+(i?54:63),y+11.5f+i*15,3.5f,p.white);}
    }
}

static void DrawVersionCard(ID2D1DeviceContext*& context, bool& fluidUi, bool& glass, bool& modern,
    D2D1_MATRIX_3X2_F& before) {
    D2D1_COLOR_F card = Hex(fluidUi ? 0x66F4EEF8 : glass ? 0x589BA6B1 : 0x747E878C);
    D2D1_COLOR_F rim = fluidUi ? fluid::Pale(176) : Hex(0x78FFFFFF);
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
        Disc(context, x + 12, 23, 8, Rgb(0xF4F8F5));
        Fill(context, Box(x + 25, 20, 18, 3), 1.5f, Hex(0xDAFFFFFF));
    }
    piece(Box(9, 41, 112, 25), 12);
    for (int i = 0; i < 4; ++i) Disc(context, 25 + float(i) * 27, 53.5f, 7.5f, Hex(0x70FFFFFF));
    for (int i = 0; i < 2; ++i) {
        float top = 72 + float(i) * 21;
        piece(Box(9, top, modern ? 88.f : 112.f, 16), 8);
        Fill(context, Box(9, top, i == 0 ? 58.f : 31.f, 16), 8, Rgb(0xF4F8F5));
        if (modern) Disc(context, 113, top + 8, 8, Hex(0x90FFFFFF));
        else Disc(context, 110, top + 8, 5, Hex(0x90FFFFFF));
    }
    piece(Box(9, 114, 112, 9), 4.5f);
    if (fluidUi) {
        D2D1_RECT_F tag = Box(80, 2, 46, 13);
        Fill(context, tag, 6.5f, Rgb(0xFF8A3D));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Rgb(0xFFFFFF), brush.Put());
        Text::Draw(context, L"BETA", Text::Format(8.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center), tag, brush.Get());
    }
    context->SetTransform(before);
}

void VersionPreview(ID2D1DeviceContext* context, int version, const D2D1_RECT_F& at) {
    if (!context) return;
    bool glass = version >= 95, modern = version >= 90, fluidUi = version >= 100;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Translation(at.left, at.top) * before);
    if (fluidUi) {
        // Red Dot 2026 Fluid AI preview: OLED black frame, concave top-notched warm mesh, 3D orb, crisp white + spatial pills.
        Fill(context, Box(0, 0, 130, 132), 16, Rgb(0x090A0D));
        fluid_look::Sheet sheet;
        sheet.box = Box(6, 7, 118, 118);
        sheet.corner = 18;
        sheet.edge = 0;
        sheet.depth = 12;
        sheet.at = 65;
        sheet.wide = 42;
        if (auto membrane = fluid_look::Membrane(context, sheet)) {
            fluid_look::Field(context, sheet.box, membrane.Get(), 1.f);
            fluid_look::CrownGlow(context, sheet.box, D2D1::Point2F(65, 19), .85f);
        }
        fluid_look::Orb(context, D2D1::Point2F(65, 10), 5.5f, .18f, 1.f);
        // Committed white full-stadium pills + spatial frosted glass badge.
        Fill(context, Box(16, 36, 98, 22), 11, Rgb(0xFFFFFF));
        Disc(context, 28, 47, 6.5f, fluid::Glow(220));
        Fill(context, Box(40, 42, 34, 3), 1.5f, Rgb(0x9BA0AC));
        Fill(context, Box(40, 48, 56, 3.5f), 1.75f, Rgb(0x1B1E26));
        fluid_look::SpatialPill(context, Box(16, 65, 98, 18), 9, .95f);
        Fill(context, Box(28, 72.5f, 64, 3), 1.5f, Rgb(0xFFFFFF));
        Fill(context, Box(16, 90, 66, 22), 11, Rgb(0xFFFFFF));
        Fill(context, Box(26, 96, 24, 3), 1.5f, Rgb(0x9BA0AC));
        Fill(context, Box(26, 102, 42, 3.5f), 1.75f, Rgb(0x1B1E26));
        fluid_look::SpatialPill(context, Box(86, 90, 28, 22), 11, .95f);
        D2D1_RECT_F tag = Box(80, 2, 46, 13);
        Fill(context, tag, 6.5f, Rgb(0xF46A2E));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Rgb(0xFFFFFF), brush.Put());
        Text::Draw(context, L"BETA", Text::Format(8.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center), tag, brush.Get());
        context->SetTransform(before);
        return;
    }
    Fill(context, Box(0, 0, 130, 132), 16, Rgb(glass ? 0x456A7A : 0x454B50));
    if (glass) {
        D2D1_RECT_F glow = Box(4, 4, 122, 124);
        Gradient(context, glow, 13, D2D1::Point2F(4, 4), D2D1::Point2F(126, 90), Rgb(0x008080), Rgb(0x6495ED));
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
    Gradient(context, Box(0, 0, w, h), 11, D2D1::Point2F(0, 0), D2D1::Point2F(w, h), Rgb(0x6C8DF2), Rgb(0xB07CE8));
    Fill(context, Box(46, style <= 0 ? 16.f : 24.f, 98, 52), 7, Hex(0xD9FFFFFF));
    const D2D1_COLOR_F apps[] = {Rgb(0xEF741D), Rgb(0x55AF39), Rgb(0x7868CF), Rgb(0xDA9B20)};
    if (style == 2) {
        Fill(context, Box(0, h - 13, w, 13), 0, Hex(0x59FFFFFF));
        Fill(context, Box(w / 2 - 42, h - 10, 28, 7), 3.5f, Hex(0xCCFFFFFF));
        for (int i = 0; i < 4; ++i) Fill(context, Box(w / 2 - 8 + float(i) * 11, h - 10, 7, 7), 2, apps[i]);
        for (int i = 0; i < 3; ++i) Fill(context, Box(w - 28 + float(i) * 8, h - 8, 3, 3), 1.5f, Hex(0xE6FFFFFF));
        Fill(context, Box(5, 3, 26, 3), 1.5f, Hex(0xE6FFFFFF));
        Fill(context, Box(w - 44, 2, 39, 5), 2.5f, Hex(0xB3FFFFFF));
    } else {
        Fill(context, Box(w / 2 - 52, h - 20, 104, 16), 4, Hex(0xCC1B1C22));
        Disc(context, w / 2 - 41, h - 12, 4, Rgb(0xE9EDF5));
        for (int i = 0; i < 4; ++i) Fill(context, Box(w / 2 - 30 + float(i) * 13, h - 16, 8, 8), 2.5f, apps[i]);
        Fill(context, Box(w - 42, h - 16, 30, 8), 4, Hex(0x99FFFFFF));
    }
    if (style < 0) {
        for (float y : {24.f, 36.f, 48.f}) Fill(context, Box(58, y, 74, 4), 2, Hex(0xB3FFFFFF));
        Disc(context, 89, 26, 5, Rgb(0x3478FD));
        Disc(context, 73, 38, 5, Rgb(0x3478FD));
        Disc(context, 113, 50, 5, Rgb(0x3478FD));
    }
    if (style == 1) Fill(context, Box(w / 2 - 26, 5, 52, 13), 6.5f, Rgb(0x111114));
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

void Picture(ID2D1DeviceContext* context, const std::wstring& path, const D2D1_RECT_F& box, float radius) {
    static std::map<std::wstring, Com<ID2D1Bitmap>> cache;
    if (!context) return;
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
                                            WICBitmapPaletteTypeCustom)))
            context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(found->second.Put()));
    }
    if (found->second) draw::Cover(context, found->second.Get(), box, radius);
}

D2D1_COLOR_F WallpaperAccent() { return fluid::WallpaperLight(); }

}  // namespace otb::settings
