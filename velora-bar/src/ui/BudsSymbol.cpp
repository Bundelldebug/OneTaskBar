#include "ui/BudsSymbol.h"

#include <algorithm>
#include <regex>
#include <cwctype>

#include "gfx/Graphics.h"
#include "shell/PackageLogo.h"
#include "system/OutputDevices.h"
#include "ui/Glyphs.h"
#include "ui/OutputIcons.h"

namespace otb {

namespace {

// BudsDeviceData.SymbolFile.
const wchar_t* SymbolFile(const std::wstring& output) {
    std::wstring model = BudsModelName(output);
    if (model == L"BudsOn") return L"ic_able_left_dark.png";
    if (model.rfind(L"Buds4", 0) == 0) return L"ic_buds4f_left_dark.png";
    if (model.rfind(L"Buds3", 0) == 0) return L"ic_buds3_left_dark.png";
    return model.empty() ? L"ic_buds_pair_dark.png" : L"ic_tws_left_dark.png";
}

BudsSymbol& OutputSymbol() {
    static BudsSymbol symbol;
    return symbol;
}

}  // namespace

bool DrawOutputBuds(ID2D1DeviceContext* context, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size, bool muted) {
    bool drawn = OutputSymbol().Output(context, output, ink, center, size);
    if (!drawn) {
        const char* glyph = OutputProfileFor(output).glyph;
        if (!glyph)
            return false;
        glyphs::Draw(context, glyph, ink, center, size);
    }
    if (muted)
        output_icons::Slash(context, ink, center, size);
    return true;
}

void ReleaseOutputBuds() { OutputSymbol().Reset(); }

void BudsSymbol::Reset() {
    mask.Reset();
    knownApp.clear();
    knownOutput.clear();
    checkedOutput.clear();
    checkedBuds = false;
    file.clear();
    device = nullptr;
    retry = 0;
}

bool BudsSymbol::Output(ID2D1DeviceContext* context, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size) {
    if (output.empty())
        return false;
    if (output != checkedOutput) {
        checkedOutput = output;
        checkedBuds = IsBudsName(output);
    }
    if (checkedBuds)
        return Draw(context, L"SAMSUNGELECTRONICSCO.LTD.GalaxyBuds_3c1yjt4zspk6g!App", output, ink, center, size);
    const auto& profile = OutputProfileFor(output);
    if (!profile.glyph)
        return false;
    glyphs::Draw(context, profile.glyph, ink, center, size);
    return true;
}

bool BudsSymbol::LoadBudsSymbol(ID2D1DeviceContext*& context, const std::wstring& appId, const std::wstring& output,
    size_t& bang, auto& current) {
    knownApp = appId;
    knownOutput = output;
    device = current.Get();
    mask = {};
    retry = GetTickCount64() + 5000;
    std::wstring folder = PackageFolder(appId.substr(0, bang));
    if (folder.empty()) return true;
    folder += L"\\Assets\\Battery\\";
    file = folder + SymbolFile(output);
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) file = folder + L"ic_buds_pair_dark.png";
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICFormatConverter> converter;
    Com<IWICBitmapScaler> scaler;
    if (FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) ||
        FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(wic->CreateBitmapScaler(scaler.Put())))
        return true;
    UINT width = 0, height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || !width || !height)
        return true;
    double scale = std::min(1.0, 96.0 / std::max(width, height));
    if (FAILED(scaler->Initialize(frame.Get(), std::max(1u, UINT(width * scale)), std::max(1u, UINT(height * scale)), WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
        FAILED(context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, mask.Put())))
        return true;
    return false;
}

bool BudsSymbol::Draw(ID2D1DeviceContext* context, const std::wstring& appId, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center,
                      float size) {
    size_t bang = appId.find(L'!');
    if (bang == std::wstring::npos) return false;
    Com<ID2D1Device> current;
    context->GetDevice(current.Put());
    if (appId != knownApp || output != knownOutput || current.Get() != device || (!mask && GetTickCount64() >= retry)) {
        if (LoadBudsSymbol(context, appId, output, bang, current)) return false;
    }
    if (!mask) return false;
    D2D1_SIZE_F source = mask->GetSize();
    if (source.width <= 0 || source.height <= 0) return false;
    float scale = size / std::max(source.width, source.height);
    D2D1_RECT_F box = D2D1::RectF(center.x - source.width * scale / 2, center.y - source.height * scale / 2, center.x + source.width * scale / 2,
                                  center.y + source.height * scale / 2);
    Com<ID2D1SolidColorBrush> brush;
    if (FAILED(context->CreateSolidColorBrush(ink, brush.Put()))) return false;
    D2D1_ANTIALIAS_MODE before = context->GetAntialiasMode();
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    context->FillOpacityMask(mask.Get(), brush.Get(), D2D1_OPACITY_MASK_CONTENT_GRAPHICS, box, D2D1::RectF(0, 0, source.width, source.height));
    context->SetAntialiasMode(before);
    return true;
}

}  // namespace otb
