#include "shell/Icons.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "core/Log.h"

namespace otb {

namespace {
std::map<std::wstring, Com<ID2D1Bitmap>>& Cache() {
    static std::map<std::wstring, Com<ID2D1Bitmap>> cache;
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

// Files whose shell thumbnail fails (some shortcuts and installers): the icon resource in the file itself.
Com<ID2D1Bitmap> FromFileIcon(ID2D1DeviceContext* context, const std::wstring& path, int pixels) {
    Com<ID2D1Bitmap> result;
    HICON icon = nullptr;
    UINT id = 0;
    if (PrivateExtractIconsW(path.c_str(), 0, pixels, pixels, &icon, &id, 1, 0) != 1 || !icon) {
        SHFILEINFOW info{};
        if (!SHGetFileInfoW(path.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON) || !info.hIcon) return result;
        icon = info.hIcon;
    }
    Com<IWICBitmap> bitmap;
    if (SUCCEEDED(Graphics::Instance().Wic()->CreateBitmapFromHICON(icon, bitmap.Put()))) result = FromWic(context, bitmap.Get());
    DestroyIcon(icon);
    return result;
}

Com<ID2D1Bitmap> Load(ID2D1DeviceContext* context, const std::wstring& source, int pixels) {
    Com<ID2D1Bitmap> result;
    bool file = source.rfind(L"shell:", 0) != 0;
    Com<IShellItemImageFactory> factory;
    HBITMAP handle = nullptr;
    if (FAILED(SHCreateItemFromParsingName(source.c_str(), nullptr, __uuidof(IShellItemImageFactory), factory.PutVoid())) ||
        FAILED(factory->GetImage(SIZE{pixels, pixels}, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &handle)) || !handle)
        return file ? FromFileIcon(context, source, pixels) : result;
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmap> bitmap;
    // Shell images carry straight alpha; WIC premultiplies it for Direct2D.
    if (SUCCEEDED(wic->CreateBitmapFromHBITMAP(handle, nullptr, WICBitmapUseAlpha, bitmap.Put()))) result = FromWic(context, bitmap.Get());
    DeleteObject(handle);
    if (!result && file) result = FromFileIcon(context, source, pixels);
    return result;
}
}  // namespace

ID2D1Bitmap* Icons::Get(ID2D1DeviceContext* context, const std::wstring& source, int pixels) {
    if (source.empty()) return nullptr;
    std::wstring key = source + L"|" + std::to_wstring(pixels);
    auto& cache = Cache();
    auto found = cache.find(key);
    if (found != cache.end()) return found->second.Get();
    auto bitmap = Load(context, source, pixels);
    if (!bitmap) Log("icons", "no icon for " + Narrow(source));
    return (cache[key] = bitmap).Get();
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
    Cache().clear();
    auto& state = ThumbState();
    std::lock_guard<std::mutex> lock(state.gate);
    state.ready.clear();
    state.bitmaps.clear();
}

}  // namespace otb
