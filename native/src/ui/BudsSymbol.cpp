#include "ui/BudsSymbol.h"

#include <algorithm>
#include <regex>

#include "gfx/Graphics.h"
#include "shell/PackageLogo.h"

namespace otb {

namespace {

bool Has(const std::wstring& name, const wchar_t* pattern) {
    return std::regex_search(name, std::wregex(pattern, std::regex::ECMAScript | std::regex::icase));
}

// BudsDeviceData.SymbolFile.
const wchar_t* SymbolFile(const std::wstring& output) {
    if (!IsBudsName(output)) return L"ic_buds_pair_dark.png";
    if (Has(output, L"buds\\s*(on|able)")) return L"ic_able_left_dark.png";
    if (Has(output, L"buds\\s*4")) return L"ic_buds4f_left_dark.png";
    if (Has(output, L"buds\\s*3")) return L"ic_buds3_left_dark.png";
    return L"ic_tws_left_dark.png";
}

}  // namespace

bool IsBudsName(const std::wstring& name) { return Has(name, L"galaxy\\s*buds|buds\\s*([0-9]|pro|live|fe|plus|core|on|able)|버즈"); }

bool DrawOutputBuds(ID2D1DeviceContext* context, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size) {
    if (output.empty() || !IsBudsName(output)) return false;
    // Never destroyed: its bitmap must not be released after the drawing devices have gone.
    static BudsSymbol* symbol = new BudsSymbol();
    return symbol->Draw(context, L"SAMSUNGELECTRONICSCO.LTD.GalaxyBuds_3c1yjt4zspk6g!App", output, ink, center, size);
}

bool BudsSymbol::Draw(ID2D1DeviceContext* context, const std::wstring& appId, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center,
                      float size) {
    size_t bang = appId.find(L'!');
    if (bang == std::wstring::npos) return false;
    std::wstring key = appId + L"|" + output;
    Com<ID2D1Device> current;
    context->GetDevice(current.Put());
    if (key != known || current.Get() != device) {
        known = key;
        device = current.Get();
        mask = {};
        std::wstring folder = PackageFolder(appId.substr(0, bang));
        if (folder.empty()) return false;
        folder += L"\\Assets\\Battery\\";
        file = folder + SymbolFile(output);
        if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) file = folder + L"ic_buds_pair_dark.png";
        auto* wic = Graphics::Instance().Wic();
        Com<IWICBitmapDecoder> decoder;
        Com<IWICBitmapFrameDecode> frame;
        Com<IWICFormatConverter> converter;
        if (FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) ||
            FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(wic->CreateFormatConverter(converter.Put())) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
            FAILED(context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, mask.Put())))
            return false;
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
