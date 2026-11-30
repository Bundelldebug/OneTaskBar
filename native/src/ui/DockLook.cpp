#include "ui/DockLook.h"

#include <wincodec.h>

#include <algorithm>
#include <string>

#include "core/Log.h"
#include "ui/Draw.h"

namespace otb {

namespace {

struct Look {
    int mode = 0;
    D2D1_COLOR_F solid{0xBA / 255.f, 0xC1 / 255.f, 0xC7 / 255.f, 1};
    std::wstring picture;
    bool dockTuned = false, startTuned = false, panelsTinted = false;
    int startBlur = 16;
    D2D1_COLOR_F dockTint{}, startTint{};
    int dockBlur = 16;
} look;

// The picture, decoded once per file (at most 1200 on its longer side) and kept on the device that draws it.
std::wstring loadedFile;
Com<IWICBitmapSource> loadedPicture;
Com<ID2D1Bitmap> deviceBitmap;
ID2D1Device* deviceOwner = nullptr;

// "#RRGGBB" or "#AARRGGBB"; the alpha is replaced by the caller.
bool Hex(const std::wstring& text, D2D1_COLOR_F& colour) {
    if ((text.size() != 7 && text.size() != 9) || text[0] != L'#') return false;
    unsigned value = 0;
    for (size_t i = text.size() - 6; i < text.size(); ++i) {
        wchar_t c = text[i];
        int digit = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
        if (digit < 0) return false;
        value = value * 16 + unsigned(digit);
    }
    colour = D2D1::ColorF(((value >> 16) & 255) / 255.f, ((value >> 8) & 255) / 255.f, (value & 255) / 255.f, 1);
    return true;
}

void Load(const std::wstring& file) {
    if (file == loadedFile) return;
    loadedFile = file;
    loadedPicture.Reset();
    deviceBitmap.Reset();
    deviceOwner = nullptr;
    // A rooted local file of at most 16 MB (DockAppearance.Load).
    if (file.size() < 3 || file[1] != L':') return;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info) || info.nFileSizeHigh || info.nFileSizeLow > 16777216) return;
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> converter;
    Com<IWICBitmap> kept;
    UINT width = 0, height = 0;
    if (FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) ||
        FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(frame->GetSize(&width, &height)) || !width || !height || width > 100000 || height > 100000) {
        Log("dock-look", "picture not read");
        return;
    }
    double shrink = std::min(1.0, 1200.0 / std::max(width, height));
    if (FAILED(wic->CreateBitmapScaler(scaler.Put())) ||
        FAILED(scaler->Initialize(frame.Get(), std::max(1u, UINT(width * shrink)), std::max(1u, UINT(height * shrink)), WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
        FAILED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, kept.Put()))) {
        Log("dock-look", "picture not decoded");
        return;
    }
    loadedPicture = Com<IWICBitmapSource>(kept.Get());
    kept.Get()->AddRef();
}

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour) {
    float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), brush.Get());
}

bool Tuned(const Json& settings, const char* colourKey, const wchar_t* fallback, const char* opacityKey, D2D1_COLOR_F& tint) {
    if (!Hex(settings[colourKey].String(), tint)) Hex(fallback, tint);
    tint.a = float(std::clamp(settings[opacityKey].Number(30), 0.0, 100.0) / 100);
    return true;
}

}  // namespace

void dock_look::Reload(const Json& settings) {
    int kind = int(settings["DockBackgroundKind"].Number(0));
    look.mode = kind == 3 ? IconsOnly : kind == 2 ? Picture : kind == 1 || settings["DockSolidBackground"].Bool(false) ? Solid : Glass;
    if (!Hex(settings["DockBackgroundColor"].String(), look.solid)) Hex(L"#BAC1C7", look.solid);
    look.picture = settings["DockBackgroundImage"].String();
    look.dockTuned = settings["DockMaterialCustom"].Bool(false) && Tuned(settings, "DockMaterialColor", L"#52616D", "DockMaterialOpacity", look.dockTint);
    look.startTuned = settings["StartMaterialCustom"].Bool(false) && Tuned(settings, "StartMaterialColor", L"#3D4854", "StartMaterialOpacity", look.startTint);
    look.dockBlur = int(settings["DockMaterialBlur"].Number(16));
    look.startBlur = int(settings["StartMaterialBlur"].Number(16));
    look.panelsTinted = settings["PanelsUseDockColor"].Bool(false);
}

int dock_look::Mode() { return look.mode; }

bool dock_look::Blurred() { return look.mode == Glass && !(look.dockTuned && look.dockBlur == 0); }
float dock_look::Blur() { return look.dockTuned && look.mode == Glass ? float(std::clamp(look.dockBlur, 0, 40)) : -1.f; }

bool dock_look::PaintDock(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    if (look.mode == IconsOnly) return true;
    if (look.mode == Glass) {
        if (!look.dockTuned) return false;
        Fill(context, box, radius, look.dockTint);
        return true;
    }
    // The picture is read when first drawn: settings load before the graphics factories exist.
    if (look.mode == Picture) Load(look.picture);
    if (look.mode == Picture && loadedPicture) {
        Com<ID2D1Device> device;
        context->GetDevice(device.Put());
        if (device.Get() != deviceOwner) {
            deviceBitmap.Reset();
            Com<ID2D1Bitmap1> bitmap;
            if (SUCCEEDED(context->CreateBitmapFromWicBitmap(loadedPicture.Get(), nullptr, bitmap.Put()))) {
                deviceBitmap = Com<ID2D1Bitmap>(bitmap.Get());
                bitmap.Get()->AddRef();
                deviceOwner = device.Get();
            }
        }
        if (deviceBitmap) {
            draw::Cover(context, deviceBitmap.Get(), box, std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2));
            return true;
        }
    }
    Fill(context, box, radius, look.solid);
    return true;
}

bool dock_look::StartBlurred() { return !(look.startTuned && look.startBlur == 0); }
float dock_look::StartBlur() { return look.startTuned ? float(std::clamp(look.startBlur, 0, 40)) : -1.f; }

bool dock_look::PaintStart(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    if (!look.startTuned) return false;
    Fill(context, box, radius, look.startTint);
    return true;
}

bool dock_look::PanelFill(bool dark, D2D1_COLOR_F& fill) {
    if (!look.panelsTinted) return false;
    // PanelTint.Surface: the colour darkened enough for white words, at the panel's opacity.
    float factor = dark ? .18f : .34f;
    fill = D2D1::ColorF(look.solid.r * factor, look.solid.g * factor, look.solid.b * factor, dark ? .88f : .30f);
    return true;
}

}  // namespace otb
