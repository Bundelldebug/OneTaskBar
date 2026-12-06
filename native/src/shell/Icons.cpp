#include "shell/Icons.h"
#include "ui/LiveActivityView.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <vector>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>
#include <cwctype>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/PackageLogo.h"
#include "shell/Pins.h"
#include "ui/IconShape.h"

namespace otb {

namespace {
using IconKey = std::tuple<std::wstring, int, std::wstring, bool>;
struct CachedIcon {
    Com<ID2D1Bitmap> bitmap;
    ULONGLONG retry = 0;
};
std::map<IconKey, CachedIcon>& Cache() {
    static std::map<IconKey, CachedIcon> cache;
    return cache;
}

Com<ID2D1Bitmap> FromWic(ID2D1DeviceContext* context, IWICBitmapSource* source) {
    Com<ID2D1Bitmap> result;
    Com<IWICFormatConverter> converter;
    auto* wic = Graphics::Instance().Wic();
    if (SUCCEEDED(wic->CreateFormatConverter(converter.Put())) &&
        SUCCEEDED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)))
        context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, result.Put());
    return result;
}

// The same icon as Load, as a device-independent WIC bitmap, for the prefetch worker.
Com<IWICBitmap> LoadRaw(const std::wstring& source, int pixels) {
    Com<IWICBitmap> bitmap;
    // A packaged app: its own unplated logo first, as AppIcons does with TaskbarLogo before the shell icon.
    if (source.rfind(L"shell:AppsFolder\\", 0) == 0 && source.find(L'!') != std::wstring::npos) {
        std::wstring logo = PackageLogoFile(source.substr(17), std::max(160, pixels));
        Com<IWICBitmapDecoder> decoder;
        Com<IWICBitmapFrameDecode> frame;
        auto* factory = Graphics::Instance().Wic();
        UINT w = 0, h = 0;
        if (!logo.empty() &&
            SUCCEEDED(factory->CreateDecoderFromFilename(logo.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.Put())) &&
            SUCCEEDED(decoder->GetFrame(0, frame.Put())) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h) {
            // TaskbarLogo decodes at 160 px wide (DecodePixelWidth); the theme samples that picture, not the file.
            Com<IWICBitmapScaler> scaler;
            UINT sw = std::min(w, UINT(std::max(160, pixels)));
            UINT sh = std::max(1u, UINT((unsigned long long)h * sw / w));
            if (SUCCEEDED(factory->CreateBitmapScaler(scaler.Put())) &&
                SUCCEEDED(scaler->Initialize(frame.Get(), sw, sh, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(factory->CreateBitmapFromSource(scaler.Get(), WICBitmapCacheOnLoad, bitmap.Put())))
                return bitmap;
        }
        bitmap = {};
    }
    // a picture file (an album cover): decoded as a picture, its middle square scaled to the size, not the file type's icon.
    {
        const auto dot = source.find_last_of(L'.');
        std::wstring extension = dot == std::wstring::npos ? L"" : source.substr(dot);
        for (auto& c : extension) c = wchar_t(towlower(c));
        if (extension == L".jpg" || extension == L".jpeg" || extension == L".png" || extension == L".webp" || extension == L".bmp" || extension == L".cover") {
            auto* factory = Graphics::Instance().Wic();
            Com<IWICBitmapDecoder> decoder;
            Com<IWICBitmapFrameDecode> frame;
            UINT w = 0, h = 0;
            if (SUCCEEDED(factory->CreateDecoderFromFilename(source.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.Put())) &&
                SUCCEEDED(decoder->GetFrame(0, frame.Put())) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h) {
                const UINT side = std::min(w, h);
                WICRect middle{INT((w - side) / 2), INT((h - side) / 2), INT(side), INT(side)};
                Com<IWICBitmapClipper> clipper;
                Com<IWICBitmapScaler> scaler;
                const UINT size = UINT(std::clamp(pixels, 16, 512));
                if (SUCCEEDED(factory->CreateBitmapClipper(clipper.Put())) && SUCCEEDED(clipper->Initialize(frame.Get(), &middle)) &&
                    SUCCEEDED(factory->CreateBitmapScaler(scaler.Put())) && SUCCEEDED(scaler->Initialize(clipper.Get(), size, size, WICBitmapInterpolationModeFant)))
                    factory->CreateBitmapFromSource(scaler.Get(), WICBitmapCacheOnLoad, bitmap.Put());
            }
            return bitmap;
        }
    }
    // "window:<handle>": the icon a window gives itself (a web app's window carries its site's icon).
    if (source.rfind(L"window:", 0) == 0) {
        HWND window = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(std::wcstoull(source.c_str() + 7, nullptr, 16)));
        DWORD_PTR result = 0;
        HICON icon = nullptr;
        if (IsWindow(window)) {
            if (SendMessageTimeoutW(window, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &result) && result) icon = reinterpret_cast<HICON>(result);
            if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICON));
            if (!icon && SendMessageTimeoutW(window, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &result) && result) icon = reinterpret_cast<HICON>(result);
        }
        if (icon) Graphics::Instance().Wic()->CreateBitmapFromHICON(icon, bitmap.Put());  // the window owns the icon
        return bitmap;
    }
    bool file = source.rfind(L"shell:", 0) != 0;
    Com<IShellItemImageFactory> factory;
    HBITMAP handle = nullptr;
    auto* wic = Graphics::Instance().Wic();
    if (SUCCEEDED(SHCreateItemFromParsingName(source.c_str(), nullptr, __uuidof(IShellItemImageFactory), factory.PutVoid())) &&
        SUCCEEDED(factory->GetImage(SIZE{pixels, pixels}, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &handle)) && handle) {
        wic->CreateBitmapFromHBITMAP(handle, nullptr, WICBitmapUseAlpha, bitmap.Put());
        DeleteObject(handle);
    }
    if (!bitmap && file) {
        HICON icon = nullptr;
        UINT id = 0;
        if (PrivateExtractIconsW(source.c_str(), 0, pixels, pixels, &icon, &id, 1, 0) == 1 && icon) {
            wic->CreateBitmapFromHICON(icon, bitmap.Put());
            DestroyIcon(icon);
        }
    }
    return bitmap;
}

Com<IWICBitmap> LoadWic(const std::wstring& source, int pixels) { return TrimIconPadding(LoadRaw(source, pixels)); }

struct Prefetched {
    std::mutex gate;
    std::map<std::wstring, Com<IWICBitmap>> ready;
};
Prefetched& PrefetchState() {
    static Prefetched state;
    return state;
}
}  // namespace

Com<IWICBitmap> TrimIconPadding(Com<IWICBitmap> source) {
    if (!source) return source;
    UINT w = 0, h = 0;
    Com<IWICImagingFactory> wic;
    if (FAILED(source->GetSize(&w, &h)) || w < 2 || h < 2 || w > 2048 || h > 2048 ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid())))
        return source;
    Com<IWICBitmapSource> from(source.Get());
    source->AddRef();
    if (w > 256 || h > 256) {
        Com<IWICBitmapScaler> scaler;
        UINT longest = std::max(w, h);
        UINT sw = std::max(1u, w * 256 / longest), sh = std::max(1u, h * 256 / longest);
        if (FAILED(wic->CreateBitmapScaler(scaler.Put())) || FAILED(scaler->Initialize(source.Get(), sw, sh, WICBitmapInterpolationModeFant))) return source;
        from = {};
        scaler->QueryInterface(__uuidof(IWICBitmapSource), from.PutVoid());
        w = sw;
        h = sh;
    }
    Com<IWICFormatConverter> converter;
    std::vector<BYTE> pixels(size_t(w) * h * 4);
    if (FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(from.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
        FAILED(converter->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data())))
        return source;
    int left = int(w), top = int(h), right = -1, bottom = -1;
    for (int y = 0; y < int(h); y++)
        for (int x = 0; x < int(w); x++) {
            if (pixels[(size_t(y) * w + x) * 4 + 3] <= 24) continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    if (right < left) return source;
    int pad = std::max(1, int(std::ceil(std::max(right - left + 1, bottom - top + 1) * .025)));
    left = std::max(0, left - pad);
    top = std::max(0, top - pad);
    right = std::min(int(w) - 1, right + pad);
    bottom = std::min(int(h) - 1, bottom + pad);
    if (left == 0 && top == 0 && right == int(w) - 1 && bottom == int(h) - 1) return source;
    int cw = right - left + 1, ch = bottom - top + 1;
    Com<IWICBitmap> cut;
    if (FAILED(wic->CreateBitmapFromMemory(UINT(cw), UINT(ch), GUID_WICPixelFormat32bppPBGRA, w * 4, UINT(pixels.size() - (size_t(top) * w + left) * 4),
                                           pixels.data() + (size_t(top) * w + left) * 4, cut.Put())))
        return source;
    return cut;
}

Com<IWICBitmap> Icons::Original(const std::wstring& source, int pixels) { return LoadWic(source, pixels); }

void Icons::Prefetch(const std::vector<std::pair<std::wstring, int>>& wanted) {
    if (wanted.empty()) return;
    // One background worker, at idle priority, so the panels open with their icons already decoded (the C# catalog
    // loads its icons ahead of time too).
    std::thread([wanted] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto& state = PrefetchState();
        for (const auto& [source, pixels] : wanted) {
            if (source.empty()) continue;
            std::wstring key = source + L"|" + std::to_wstring(pixels);
            {
                std::lock_guard<std::mutex> lock(state.gate);
                if (state.ready.count(key)) continue;
            }
            auto bitmap = LoadWic(source, pixels);
            std::lock_guard<std::mutex> lock(state.gate);
            state.ready[key] = bitmap;
        }
        if (SUCCEEDED(init)) CoUninitialize();
    }).detach();
}

namespace {
int squircle = -1;  // the SquircleIcons option, read again after Clear
}  // namespace

namespace {
// The full path of a running program with this file name (from its windows), or empty.
std::wstring RunningProgram(const std::wstring& leaf) {
    struct Look {
        const std::wstring* leaf;
        std::wstring path;
    } look{&leaf};
    EnumWindows([](HWND window, LPARAM data) {
        auto* into = reinterpret_cast<Look*>(data);
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle) return TRUE;
        wchar_t image[MAX_PATH] = L"";
        DWORD size = MAX_PATH;
        bool read = QueryFullProcessImageNameW(handle, 0, image, &size);
        CloseHandle(handle);
        if (!read) return TRUE;
        const wchar_t* name = wcsrchr(image, L'\\');
        if (_wcsicmp(name ? name + 1 : image, into->leaf->c_str()) != 0) return TRUE;
        into->path = image;
        return FALSE;
    }, LPARAM(&look));
    return look.path;
}
}  // namespace

ID2D1Bitmap* Icons::Get(ID2D1DeviceContext* context, const std::wstring& source, int pixels, const std::wstring& identity, bool themed) {
    if (source.empty()) return nullptr;
    std::wstring key = source + L"|" + std::to_wstring(pixels);
    std::wstring who = !identity.empty() ? identity : source.rfind(L"shell:AppsFolder\\", 0) == 0 ? source.substr(17) : source;
    std::wstring normalized = themed ? who : L"";
    std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](wchar_t value) { return wchar_t(std::towlower(value)); });
    IconKey cacheKey{source, pixels, std::move(normalized), themed};
    auto& cache = Cache();
    auto found = cache.find(cacheKey);
    if (found != cache.end()) {
        if (found->second.bitmap || GetTickCount64() < found->second.retry)
            return found->second.bitmap.Get();
        cache.erase(found);
    }
    Com<IWICBitmap> raw;
    {
        auto& state = PrefetchState();
        std::lock_guard<std::mutex> lock(state.gate);
        auto ready = state.ready.find(key);
        if (ready != state.ready.end()) {
            raw = ready->second;
            state.ready.erase(ready);
        }
    }
    if (!raw) raw = LoadWic(source, pixels);
    // an app known only by its program's name ("shell:AppsFolder\\whale.exe", as some browsers name
    // themselves to media and notifications): the icon of that program while it runs, else of the name itself.
    if (!raw) {
        std::wstring leaf = source.rfind(L"shell:AppsFolder\\", 0) == 0 ? source.substr(17) : source;
        if (leaf.size() > 4 && leaf.find(L'\\') == std::wstring::npos && _wcsicmp(leaf.c_str() + leaf.size() - 4, L".exe") == 0) {
            std::wstring path = RunningProgram(leaf);
            if (!path.empty()) raw = LoadWic(path, pixels);
        }
    }
    Com<ID2D1Bitmap> bitmap;
    if (raw) {
        // The C# AppIcons.Visual runs every icon through the squircle theme when the option is on.
        if (squircle < 0) squircle = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["SquircleIcons"].Bool(false) ? 1 : 0;
        bitmap = themed ? iconshape::Theme(context, raw.Get(), pixels, who, squircle == 1) : FromWic(context, raw.Get());
    }
    // a source with no icon is asked again after 5 s, then 1 min, then every 10 min, and logged once — the
    // shell lookup runs on the UI thread, and an app that never has an icon (a bare exe name) used to cost one every 5 s.
    static std::map<std::wstring, int> misses;
    ULONGLONG wait = 0;
    if (!bitmap) {
        int count = ++misses[source];
        if (count == 1) Log("icons", "no icon for " + Narrow(source));
        wait = count <= 1 ? 5000 : count == 2 ? 60000 : 600000;
    } else {
        misses.erase(source);
    }
    auto& entry = cache[std::move(cacheKey)];
    entry.bitmap = std::move(bitmap);
    entry.retry = entry.bitmap ? 0 : GetTickCount64() + wait;
    return entry.bitmap.Get();
}

namespace {
struct Thumbs {
    std::mutex gate;
    std::map<std::wstring, Com<IWICBitmap>> ready;  // decoded on a worker, waiting for the UI thread
    std::set<std::wstring> pending, failed;
    std::map<std::wstring, Com<ID2D1Bitmap>> bitmaps;
};
Thumbs& ThumbState() {
    static Thumbs state;
    return state;
}
}  // namespace

ID2D1Bitmap* Icons::Thumbnail(ID2D1DeviceContext* context, const std::wstring& path, int pixels, HWND notify, UINT message) {
    if (path.empty()) return nullptr;
    auto& state = ThumbState();
    std::wstring key = path + L"|" + std::to_wstring(pixels);
    auto found = state.bitmaps.find(key);
    if (found != state.bitmaps.end()) return found->second.Get();
    {
        std::lock_guard<std::mutex> lock(state.gate);
        auto decoded = state.ready.find(key);
        if (decoded != state.ready.end()) {
            auto bitmap = FromWic(context, decoded->second.Get());
            state.ready.erase(decoded);
            return (state.bitmaps[key] = bitmap).Get();
        }
        if (state.pending.count(key) || state.failed.count(key)) return nullptr;
        state.pending.insert(key);
    }
    std::thread([key, path, pixels, notify, message] {
        HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Com<IWICBitmap> bitmap;
        Com<IShellItemImageFactory> factory;
        HBITMAP handle = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, __uuidof(IShellItemImageFactory), factory.PutVoid())) &&
            SUCCEEDED(factory->GetImage(SIZE{pixels, pixels}, SIIGBF_BIGGERSIZEOK | SIIGBF_THUMBNAILONLY, &handle)) && handle) {
            Graphics::Instance().Wic()->CreateBitmapFromHBITMAP(handle, nullptr, WICBitmapUseAlpha, bitmap.Put());
            DeleteObject(handle);
        }
        factory = {};
        {
            auto& state = ThumbState();
            std::lock_guard<std::mutex> lock(state.gate);
            state.pending.erase(key);
            if (bitmap) state.ready[key] = bitmap;
            else state.failed.insert(key);
        }
        if (bitmap && notify) PostMessageW(notify, message, 0, 0);
        if (SUCCEEDED(init)) CoUninitialize();
    }).detach();
    return nullptr;
}

void Icons::Clear() {
    live_view::ClearAppearance();
    squircle = -1;
    Cache().clear();
    iconshape::Release();
    {
        auto& prefetched = PrefetchState();
        std::lock_guard<std::mutex> lock(prefetched.gate);
        prefetched.ready.clear();
    }
    auto& state = ThumbState();
    std::lock_guard<std::mutex> lock(state.gate);
    state.ready.clear();
    state.bitmaps.clear();
}

}  // namespace otb
