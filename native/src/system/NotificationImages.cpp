#include "system/NotificationImages.h"

#include <shlwapi.h>
#include <wininet.h>
#include <xmllite.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <set>
#include <vector>

#include "core/Log.h"
#include "shell/PackageLogo.h"
#include "system/NotificationActivation.h"

namespace otb::notification_images {

namespace {

struct Source {
    std::wstring src;
    int rank = 0;  // appLogoOverride over hero over inline
    bool round = false;
};

std::wstring Attribute(IXmlReader* reader, const wchar_t* name) {
    std::wstring result;
    if (reader->MoveToAttributeByName(name, nullptr) == S_OK) {
        const wchar_t* value = nullptr;
        if (SUCCEEDED(reader->GetValue(&value, nullptr)) && value) result = value;
    }
    reader->MoveToElement();
    return result;
}

Source Find(const std::wstring& xml, Source* artwork = nullptr) {
    Source best;
    Com<IStream> stream;
    std::wstring marked = L"\xFEFF" + xml;
    *stream.Put() = SHCreateMemStream(reinterpret_cast<const BYTE*>(marked.data()), UINT(marked.size() * sizeof(wchar_t)));
    Com<IXmlReader> reader;
    if (!stream || FAILED(CreateXmlReader(__uuidof(IXmlReader), reader.PutVoid(), nullptr))) return best;
    reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
    if (FAILED(reader->SetInput(stream.Get()))) return best;
    std::wstring base;
    XmlNodeType node;
    while (reader->Read(&node) == S_OK) {
        if (node != XmlNodeType_Element) continue;
        const wchar_t* name = nullptr;
        if (FAILED(reader->GetLocalName(&name, nullptr)) || !name) continue;
        if (!std::wcscmp(name, L"visual") || !std::wcscmp(name, L"binding")) {
            std::wstring own = Attribute(reader.Get(), L"baseUri");
            if (!own.empty()) base = own;
        } else if (!std::wcscmp(name, L"image")) {
            std::wstring src = Attribute(reader.Get(), L"src"), placement = Attribute(reader.Get(), L"placement");
            if (src.empty()) continue;
            int rank = placement == L"appLogoOverride" ? 3 : placement == L"hero" ? 2 : 1;
            if (src.find(L':') == std::wstring::npos) src = base + src;
            if (artwork && rank < 3 && rank > artwork->rank)
                *artwork = {src, rank, false};
            if (rank <= best.rank) continue;
            best = {src, rank, Attribute(reader.Get(), L"hint-crop") == L"circle"};
        }
    }
    return best;
}

bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

// A path inside `folder`; nothing that climbs out of it.
std::wstring Within(const std::wstring& folder, std::wstring relative) {
    std::replace(relative.begin(), relative.end(), L'/', L'\\');
    if (relative.find(L"..") != std::wstring::npos) return {};
    return folder + L"\\" + relative;
}

std::wstring Unescape(std::wstring text) {
    if (text.empty()) return text;
    DWORD length = 0;
    UrlUnescapeW(text.data(), nullptr, &length, URL_UNESCAPE_INPLACE | URL_UNESCAPE_AS_UTF8);
    text.resize(std::wcslen(text.c_str()));
    return text;
}

static std::wstring ResolveLocalImage(const std::wstring& appId, const std::wstring& src, auto& starts) {
    if (starts(L"file:")) {
        wchar_t path[2084];
        DWORD length = 2084;
        if (FAILED(PathCreateFromUrlW(src.c_str(), path, &length, 0)) || PathIsUNCW(path)) return {};
        return path;
    }
    if (src.size() > 2 && src[1] == L':') return src;
    size_t bang = appId.find(L'!');
    if (bang == std::wstring::npos) return {};
    std::wstring family = appId.substr(0, bang);
    if (starts(L"ms-appx:///")) {
        std::wstring folder = PackageFolder(family);
        if (folder.empty()) return {};
        std::wstring file = Within(folder, Unescape(src.substr(11)));
        if (file.empty() || Exists(file)) return file;
        size_t dot = file.find_last_of(L'.');
        if (dot != std::wstring::npos)
            for (const wchar_t* scale : {L".scale-200", L".scale-400", L".scale-150", L".scale-100"}) {
                std::wstring scaled = file.substr(0, dot) + scale + file.substr(dot);
                if (Exists(scaled)) return scaled;
            }
        return {};
    }
    if (starts(L"ms-appdata:///")) {
        std::wstring relative = Unescape(src.substr(14));
        wchar_t local[MAX_PATH]{};
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};
        // also LocalCache (Phone Link keeps the phone apps' icons there), with any letter case.
        const wchar_t* states[][2] = {{L"local/", L"LocalState/"}, {L"roaming/", L"RoamingState/"}, {L"temp/", L"TempState/"}, {L"localcache/", L"LocalCache/"}};
        for (const auto& state : states)
            if (_wcsnicmp(relative.c_str(), state[0], std::wcslen(state[0])) == 0)
                return Within(std::wstring(local) + L"\\Packages\\" + family, state[1] + relative.substr(std::wcslen(state[0])));
    }
    return {};
}

// NativeToastAssets.Resolve: files, the sender's package files, and web pictures Windows already holds.
std::wstring Resolve(const std::wstring& appId, const std::wstring& src) {
    if (src.size() > 4096) return {};
    auto starts = [&](const wchar_t* prefix) { return _wcsnicmp(src.c_str(), prefix, std::wcslen(prefix)) == 0; };
    if (starts(L"http://") || starts(L"https://")) {
        DWORD size = 0;
        GetUrlCacheEntryInfoW(src.c_str(), nullptr, &size);
        if (!size || size > 1048576) return {};
        std::vector<BYTE> buffer(size);
        auto* info = reinterpret_cast<INTERNET_CACHE_ENTRY_INFOW*>(buffer.data());
        return GetUrlCacheEntryInfoW(src.c_str(), info, &size) && info->lpszLocalFileName ? std::wstring(info->lpszLocalFileName) : std::wstring();
    }
    return ResolveLocalImage(appId, src, starts);
}

// A centred square of at most 192 pixels, round or with soft corners.
Com<IWICBitmapSource> Square(const std::wstring& path, bool round) {
    Com<IWICBitmapSource> result;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) || data.nFileSizeHigh || data.nFileSizeLow > 8388608) return result;
    Com<IWICImagingFactory> wic;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmapClipper> clipper;
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> converter;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid())) ||
        FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) ||
        FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(frame->GetSize(&w, &h)) || !w || !h)
        return result;
    UINT side = std::min(w, h), size = std::min(side, 192u);
    WICRect middle{INT((w - side) / 2), INT((h - side) / 2), INT(side), INT(side)};
    if (FAILED(wic->CreateBitmapClipper(clipper.Put())) || FAILED(clipper->Initialize(frame.Get(), &middle)) || FAILED(wic->CreateBitmapScaler(scaler.Put())) ||
        FAILED(scaler->Initialize(clipper.Get(), size, size, WICBitmapInterpolationModeFant)) || FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)))
        return result;
    std::vector<BYTE> pixels(size_t(size) * size * 4);
    if (FAILED(converter->CopyPixels(nullptr, size * 4, UINT(pixels.size()), pixels.data()))) return result;
    float half = size / 2.f, radius = round ? half : size * .2f;
    for (UINT y = 0; y < size; ++y)
        for (UINT x = 0; x < size; ++x) {
            // The distance outside a rounded square, one pixel soft.
            float dx = std::max(0.f, std::fabs(x + .5f - half) - (half - radius)), dy = std::max(0.f, std::fabs(y + .5f - half) - (half - radius));
            float cover = std::clamp(radius - std::sqrt(dx * dx + dy * dy) + .5f, 0.f, 1.f);
            if (cover < 1)
                for (int c = 0; c < 4; ++c) {
                    BYTE& value = pixels[(size_t(y) * size + x) * 4 + c];
                    value = BYTE(value * cover);
                }
        }
    Com<IWICBitmap> bitmap;
    if (FAILED(wic->CreateBitmapFromMemory(size, size, GUID_WICPixelFormat32bppPBGRA, size * 4, UINT(pixels.size()), pixels.data(), bitmap.Put()))) return result;
    bitmap->QueryInterface(__uuidof(IWICBitmapSource), result.PutVoid());
    return result;
}

}  // namespace

Com<IWICBitmapSource> ReadArtworkFile(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) || data.nFileSizeHigh || data.nFileSizeLow > 8388608)
        return {};
    Com<IWICImagingFactory> wic;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> converter;
    Com<IWICBitmap> copy;
    UINT width = 0, height = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid())) ||
        FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) ||
        FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(frame->GetSize(&width, &height)) || !width || !height ||
        FAILED(wic->CreateBitmapScaler(scaler.Put())))
        return {};
    double fit = std::min(1.0, 512.0 / std::max(width, height));
    if (FAILED(scaler->Initialize(frame.Get(), std::max(1u, UINT(width * fit)), std::max(1u, UINT(height * fit)), WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
        FAILED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, copy.Put())))
        return {};
    return copy.As<IWICBitmapSource>();
}

Com<IWICBitmapSource> ReadXml(const std::wstring& appId, const std::wstring& xml, Com<IWICBitmapSource>* artwork) {
    if (artwork)
        artwork->Reset();
    if (xml.empty() || xml.find(L"<image") == std::wstring::npos) return {};
    Source hero;
    Source source = Find(xml, artwork ? &hero : nullptr);
    if (artwork && !hero.src.empty()) {
        auto file = Resolve(appId, hero.src);
        if (!file.empty())
            *artwork = ReadArtworkFile(file);
    }
    if (source.src.empty()) return {};
    std::wstring path = Resolve(appId, source.src);
    Com<IWICBitmapSource> picture = path.empty() ? Com<IWICBitmapSource>() : Square(path, source.round);
    // written down once per kind of address, so a picture out of reach can be found.
    if (!picture) {
        static std::set<std::wstring> told;
        std::wstring kind = source.src.substr(0, std::min<size_t>(source.src.find(L'/', 15), 60));
        if (told.insert(appId + L"|" + kind).second)
            Log("notifications", "picture out of reach for " + Narrow(appId) + ": " + Narrow(source.src.substr(0, 160)) + (path.empty() ? " (no path)" : " (unreadable)"));
    }
    return picture;
}

Com<IWICBitmapSource> Read(const std::wstring& appId, UINT32 id, Com<IWICBitmapSource>* artwork) {
    return ReadXml(appId, activation::StoredXml(appId, id), artwork);
}

}  // namespace otb::notification_images
