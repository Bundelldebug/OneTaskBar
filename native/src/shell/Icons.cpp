#include "shell/Icons.h"
#include "shell/IconLoader.h"
#include "shell/ExecutableIcon.h"
#include "ui/LiveActivityView.h"

#include <propkey.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <deque>
#include <vector>
#include <map>
#include <tuple>
#include <cwctype>

#include "core/Json.h"
#include "core/Log.h"
#include "core/RustCore.h"
#include "shell/PackageLogo.h"
#include "shell/Pins.h"
#include "shell/StartData.h"
#include "shell/WebAppId.h"
#include "ui/IconShape.h"

namespace otb {

namespace {
using IconKey = std::tuple<std::wstring, int, std::wstring, bool>;
struct CachedIcon {
    Com<ID2D1Bitmap> bitmap;
    ULONGLONG lastUsed = 0;
    int misses = 0;
    ULONGLONG retry = 0;
    ULONGLONG checkedAt = 0;
    FILETIME mtime{};
    ULONGLONG fileSize = 0;
    FILETIME linkMtime{};
    ULONGLONG linkSize = 0;
    std::wstring resolvedPath;
    HICON windowIcon = nullptr;
    bool stale = false;
    bool told = false;  // RefreshStale has said that it is stale; cleared when the icon is read again
    bool refreshing = false;
};
std::map<IconKey, CachedIcon>& Cache() {
    static std::map<IconKey, CachedIcon> cache;
    return cache;
}

bool FileStamp(const std::wstring& path, FILETIME& mtime, ULONGLONG& size) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return false;
    mtime = data.ftLastWriteTime;
    size = (ULONGLONG(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    return true;
}

bool SameTime(const FILETIME& a, const FILETIME& b) {
    return a.dwLowDateTime == b.dwLowDateTime && a.dwHighDateTime == b.dwHighDateTime;
}

HICON QueryWindowIconHandle(HWND window) {
    if (!IsWindow(window) || IsHungAppWindow(window)) return nullptr;
    DWORD_PTR result = 0;
    if (SendMessageTimeoutW(window, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 12, &result) && result)
        return reinterpret_cast<HICON>(result);
    if (HICON cls = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICON))) return cls;
    if (SendMessageTimeoutW(window, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 12, &result) && result)
        return reinterpret_cast<HICON>(result);
    return nullptr;
}

// Finds the newest sibling `app-*\<exe>` when an Electron/Squirrel app updates in-place.
std::wstring FindNewestSquirrelExe(const std::wstring& path) {
    std::wstring lower = path;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    size_t marker = lower.rfind(L"\\app-");
    if (marker == std::wstring::npos) return {};
    size_t slashAfter = path.find(L'\\', marker + 5);
    if (slashAfter == std::wstring::npos || slashAfter + 1 >= path.size()) return {};
    std::wstring parent = path.substr(0, marker + 1);
    std::wstring tail = path.substr(slashAfter);  // e.g. `\Discord.exe` or `\resources\app.ico`
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW((parent + L"app-*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return {};
    std::wstring best;
    FILETIME bestTime{};
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        std::wstring candidate = parent + fd.cFileName + tail;
        FILETIME ft{};
        ULONGLONG sz = 0;
        if (!FileStamp(candidate, ft, sz)) continue;
        if (best.empty() || CompareFileTime(&ft, &bestTime) > 0) {
            best = std::move(candidate);
            bestTime = ft;
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    return best;
}

std::wstring ResolveFreshSource(const std::wstring& source) {
    if (source.empty() || source.rfind(L"shell:", 0) == 0 || source.rfind(L"window:", 0) == 0) return source;
    if (std::wstring newer = FindNewestSquirrelExe(source); !newer.empty()) return newer;
    return source;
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

Com<IWICImagingFactory> CreateWicFactory() {
    Com<IWICImagingFactory> factory;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), factory.PutVoid());
    return factory;
}

std::wstring WindowProcessPath(HWND window) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid) return {};
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};
    wchar_t path[MAX_PATH * 2]{};
    DWORD len = ARRAYSIZE(path);
    std::wstring result;
    if (QueryFullProcessImageNameW(proc, 0, path, &len) && len > 0) result.assign(path, len);
    CloseHandle(proc);
    return result;
}

// Some shell providers return S_OK with a fully transparent DIB. Let the
// HICON path reconstruct its mask instead of caching an invisible success.
static bool VisiblePixels(IWICImagingFactory* wic, IWICBitmap* bitmap) {
    if (!bitmap) return false;
    UINT w = 0, h = 0;
    Com<IWICFormatConverter> bgra;
    if (FAILED(bitmap->GetSize(&w, &h)) || !w || !h || w > 4096 || h > 4096 ||
        FAILED(wic->CreateFormatConverter(bgra.Put())) ||
        FAILED(bgra->Initialize(bitmap, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)))
        return false;
    std::vector<BYTE> pixels(size_t(w) * h * 4);
    if (FAILED(bgra->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()))) return false;
    for (size_t i = 3; i < pixels.size(); i += 4)
        if (pixels[i] >= 16) return true;
    return false;
}

// The icon a window gives itself; the window owns it.
static HICON WindowIcon(HWND window) {
    DWORD_PTR result = 0;
    HICON icon = nullptr;
    if (IsWindow(window)) {
        if (SendMessageTimeoutW(window, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &result) && result) icon = reinterpret_cast<HICON>(result);
        if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICON));
        if (!icon && SendMessageTimeoutW(window, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &result) && result) icon = reinterpret_cast<HICON>(result);
        if (!icon && SendMessageTimeoutW(window, WM_GETICON, ICON_SMALL, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &result) && result) icon = reinterpret_cast<HICON>(result);
        if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICONSM));
    }
    return icon;
}

// The picture the shell shows for a path or an apps-folder item.
static void ReadShellPicture(IWICImagingFactory* wic, const std::wstring& actual, int pixels, Com<IWICBitmap>& bitmap) {
    Com<IShellItemImageFactory> factory;
    HBITMAP handle = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(actual.c_str(), nullptr, __uuidof(IShellItemImageFactory), factory.PutVoid()))) {
        if ((SUCCEEDED(factory->GetImage(SIZE{pixels, pixels}, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &handle)) && handle) ||
            (SUCCEEDED(factory->GetImage(SIZE{pixels, pixels}, SIIGBF_RESIZETOFIT | SIIGBF_ICONONLY, &handle)) && handle)) {
            wic->CreateBitmapFromHBITMAP(handle, nullptr, WICBitmapUseAlpha, bitmap.Put());
            DeleteObject(handle);
            if (bitmap && !VisiblePixels(wic, bitmap.Get())) bitmap.Reset();
        }
    }
}

// The older ways to an icon, each tried only while there is no picture yet.
static void ReadShellIcon(IWICImagingFactory* wic, const std::wstring& actual, bool file, int pixels, Com<IWICBitmap>& bitmap) {
    if (!bitmap && file) {
        HICON icon = nullptr;
        UINT id = 0;
        if ((PrivateExtractIconsW(actual.c_str(), 0, pixels, pixels, &icon, &id, 1, 0) == 1 && icon) ||
            (pixels != 48 && PrivateExtractIconsW(actual.c_str(), 0, 48, 48, &icon, &id, 1, 0) == 1 && icon)) {
            wic->CreateBitmapFromHICON(icon, bitmap.Put());
            DestroyIcon(icon);
        }
    }
    if (!bitmap && file) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(actual.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
            wic->CreateBitmapFromHICON(sfi.hIcon, bitmap.Put());
            DestroyIcon(sfi.hIcon);
        }
    }
    if (!bitmap && !file) {
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(SHParseDisplayName(actual.c_str(), nullptr, &pidl, 0, nullptr)) && pidl) {
            SHFILEINFOW sfi{};
            if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi), SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
                wic->CreateBitmapFromHICON(sfi.hIcon, bitmap.Put());
                DestroyIcon(sfi.hIcon);
            }
            CoTaskMemFree(pidl);
        }
    }
}

static std::wstring ExpandEnv(const std::wstring& path) {
    if (path.find(L'%') == std::wstring::npos) return path;
    wchar_t expanded[MAX_PATH * 4]{};
    DWORD len = ExpandEnvironmentStringsW(path.c_str(), expanded, ARRAYSIZE(expanded));
    return (len > 0 && len < ARRAYSIZE(expanded)) ? std::wstring(expanded) : path;
}

static bool HasExtension(const std::wstring& path, const wchar_t* ext) {
    size_t len = wcslen(ext);
    return path.size() > len && _wcsicmp(path.c_str() + path.size() - len, ext) == 0;
}

static bool IsLocalFixedPath(const std::wstring& path) {
    if (path.size() <= 3 || !std::iswalpha(path[0]) || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/')) return false;
    wchar_t root[4] = {path[0], L':', L'\\', L'\0'};
    return GetDriveTypeW(root) == DRIVE_FIXED;
}

static bool IsSystemDll(const std::wstring& path) {
    if (!HasExtension(path, L".dll")) return false;
    wchar_t winDir[MAX_PATH]{};
    if (!GetWindowsDirectoryW(winDir, ARRAYSIZE(winDir))) return false;
    std::wstring root = winDir;
    if (!root.empty() && root.back() != L'\\') root += L'\\';
    std::wstring sys32 = root + L"System32\\";
    std::wstring wow64 = root + L"SysWOW64\\";
    return _wcsnicmp(path.c_str(), sys32.c_str(), sys32.size()) == 0 ||
           _wcsnicmp(path.c_str(), wow64.c_str(), wow64.size()) == 0;
}

static bool IsUpdateExe(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    const wchar_t* leaf = slash == std::wstring::npos ? path.c_str() : path.c_str() + slash + 1;
    return _wcsicmp(leaf, L"update.exe") == 0;
}

static std::wstring ResolveKnownFolderIdPath(const std::wstring& id) {
    if (id.size() < 40 || id[0] != L'{') return {};
    size_t close = id.find(L'}');
    if (close == std::wstring::npos || close + 1 >= id.size() || id[close + 1] != L'\\') return {};
    GUID folderId{};
    if (FAILED(CLSIDFromString(id.substr(0, close + 1).c_str(), &folderId))) return {};
    PWSTR base = nullptr;
    if (FAILED(SHGetKnownFolderPath(folderId, 0, nullptr, &base)) || !base) return {};
    std::wstring resolved = std::wstring(base) + id.substr(close + 1);
    CoTaskMemFree(base);
    return resolved;
}

static Com<IWICBitmap> DecodeIcoFile(IWICImagingFactory* wic, const std::wstring& path, int pixels) {
    Com<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.Put())) || !decoder)
        return {};
    UINT count = 0;
    if (FAILED(decoder->GetFrameCount(&count)) || !count) return {};
    count = std::min<UINT>(count, 64);
    int bestRank = INT_MAX;
    UINT bestIndex = 0;
    for (UINT i = 0; i < count; ++i) {
        Com<IWICBitmapFrameDecode> frame;
        UINT w = 0, h = 0;
        if (FAILED(decoder->GetFrame(i, frame.Put())) || FAILED(frame->GetSize(&w, &h)) || !w || !h) continue;
        int edge = int(std::max(w, h));
        int rank = edge >= pixels ? edge - pixels : 1000 + pixels - edge;
        if (rank < bestRank) {
            bestRank = rank;
            bestIndex = i;
        }
    }
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmap> bitmap;
    if (SUCCEEDED(decoder->GetFrame(bestIndex, frame.Put())) &&
        SUCCEEDED(wic->CreateBitmapFromSource(frame.Get(), WICBitmapCacheOnLoad, bitmap.Put())) &&
        VisiblePixels(wic, bitmap.Get()))
        return bitmap;
    return {};
}

static Com<IWICBitmap> DecodeDirectFile(IWICImagingFactory* wic, const std::wstring& rawPath, int iconIndex, int pixels,
                                        std::wstring& backingPath) {
    std::wstring actual = ResolveFreshSource(ExpandEnv(rawPath));
    if (actual.empty() || GetFileAttributesW(actual.c_str()) == INVALID_FILE_ATTRIBUTES) return {};
    if (HasExtension(actual, L".ico")) {
        auto ico = DecodeIcoFile(wic, actual, pixels);
        if (ico) backingPath = actual;
        return ico;
    }
    if (HasExtension(actual, L".exe") || (HasExtension(actual, L".dll") && !IsSystemDll(actual))) {
        auto embedded = ExecutableIcon(wic, actual, pixels, iconIndex);
        if (embedded && VisiblePixels(wic, embedded.Get())) {
            backingPath = actual;
            return embedded;
        }
    }
    return {};
}

static Com<IWICBitmap> DecodeShortcut(IWICImagingFactory* wic, const std::wstring& lnkPath, int pixels,
                                      std::wstring& backingPath) {
    Com<IShellLinkW> link;
    Com<IPersistFile> persist;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IShellLinkW), link.PutVoid())) ||
        FAILED(link->QueryInterface(__uuidof(IPersistFile), persist.PutVoid())) ||
        FAILED(persist->Load(lnkPath.c_str(), STGM_READ)))
        return {};
    wchar_t iconFile[MAX_PATH * 2]{};
    int iconIndex = 0;
    if (SUCCEEDED(link->GetIconLocation(iconFile, ARRAYSIZE(iconFile), &iconIndex)) && iconFile[0]) {
        std::wstring expanded = ResolveFreshSource(ExpandEnv(iconFile));
        if (auto direct = DecodeDirectFile(wic, expanded, iconIndex, pixels, backingPath)) return direct;
        if (IsLocalFixedPath(expanded)) backingPath = expanded;
        return {};
    }
    wchar_t target[MAX_PATH * 2]{};
    if (SUCCEEDED(link->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH)) && target[0]) {
        std::wstring expanded = ResolveFreshSource(ExpandEnv(target));
        if (HasExtension(expanded, L".exe") && !webapp::IsProxyBrowserExe(expanded) && !IsUpdateExe(expanded)) {
            if (auto direct = DecodeDirectFile(wic, expanded, 0, pixels, backingPath)) return direct;
        }
        if (IsLocalFixedPath(expanded)) backingPath = expanded;
    }
    return {};
}

static Com<IWICBitmap> DecodeAppsFolderDesktop(IWICImagingFactory* wic, const std::wstring& parsingName,
                                               const std::wstring& appId, int pixels, std::wstring& backingPath) {
    Com<IShellItem2> item;
    if (SUCCEEDED(SHCreateItemFromParsingName(parsingName.c_str(), nullptr, __uuidof(IShellItem2), item.PutVoid())) && item) {
        Com<IExtractIconW> extract;
        if (SUCCEEDED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_IExtractIconW, extract.PutVoid())) && extract) {
            wchar_t iconFile[MAX_PATH * 2]{};
            int iconIndex = 0;
            UINT flags = 0;
            if (SUCCEEDED(extract->GetIconLocation(GIL_FORSHELL, iconFile, ARRAYSIZE(iconFile), &iconIndex, &flags)) &&
                !(flags & GIL_NOTFILENAME) && iconFile[0]) {
                std::wstring expanded = ResolveFreshSource(ExpandEnv(iconFile));
                if (auto direct = DecodeDirectFile(wic, expanded, iconIndex, pixels, backingPath)) return direct;
                if (IsLocalFixedPath(expanded)) backingPath = expanded;
            }
        }
        std::wstring target;
        PWSTR rawTarget = nullptr;
        if (SUCCEEDED(item->GetString(PKEY_Link_TargetParsingPath, &rawTarget)) && rawTarget) {
            target = ResolveFreshSource(ExpandEnv(rawTarget));
            CoTaskMemFree(rawTarget);
        }
        if (target.empty() && !appId.empty() && appId.front() == L'{')
            target = ResolveFreshSource(ExpandEnv(ResolveKnownFolderIdPath(appId)));
        if (!target.empty()) {
            if (backingPath.empty() && IsLocalFixedPath(target)) backingPath = target;
            if (!webapp::IsWebApp(appId, target, target) && !webapp::IsProxyBrowserExe(target) &&
                !IsUpdateExe(target) && HasExtension(target, L".exe")) {
                if (auto direct = DecodeDirectFile(wic, target, 0, pixels, backingPath)) return direct;
            }
        }
    }
    Com<IWICBitmap> bitmap;
    ReadShellPicture(wic, parsingName, pixels, bitmap);
    ReadShellIcon(wic, parsingName, false, pixels, bitmap);
    return bitmap;
}

static Com<IWICBitmap> DecodeIconBitmap(const std::wstring& source, int& pixels, auto& bitmap, std::wstring& backingPath) {
    Com<IWICImagingFactory> wic = CreateWicFactory();
    if (!wic) return bitmap;
    // "window:<handle>": the icon a window gives itself (a web app's window carries its site's icon).
    if (source.rfind(L"window:", 0) == 0) {
        HWND window = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(std::wcstoull(source.c_str() + 7, nullptr, 16)));
        HICON icon = WindowIcon(window);
        if (icon && icon != LoadIconW(nullptr, IDI_APPLICATION))
            wic->CreateBitmapFromHICON(icon, bitmap.Put());  // the window owns the icon
        if (bitmap && !VisiblePixels(wic.Get(), bitmap.Get())) bitmap.Reset();
        if (!bitmap && IsWindow(window)) {
            std::wstring exe = WindowProcessPath(window);
            if (!exe.empty()) return DecodeIconBitmap(exe, pixels, bitmap, backingPath);
        }
        return bitmap;
    }
    if (source.rfind(L"shell:AppsFolder\\", 0) == 0) {
        std::wstring appId = source.substr(17);
        if (appId.find(L'!') == std::wstring::npos) {
            return DecodeAppsFolderDesktop(wic.Get(), source, appId, pixels, backingPath);
        }
        ReadShellPicture(wic.Get(), source, pixels, bitmap);
        ReadShellIcon(wic.Get(), source, false, pixels, bitmap);
        return bitmap;
    }
    bool file = source.rfind(L"shell:", 0) != 0;
    std::wstring actual = file ? ResolveFreshSource(ExpandEnv(source)) : source;
    if (file) {
        if (HasExtension(actual, L".lnk")) {
            if (auto direct = DecodeShortcut(wic.Get(), actual, pixels, backingPath)) return direct;
        } else if (auto direct = DecodeDirectFile(wic.Get(), actual, 0, pixels, backingPath)) {
            return direct;
        }
        if (backingPath.empty() && IsLocalFixedPath(actual)) backingPath = actual;
        if (HasExtension(actual, L".exe") && GetFileAttributesW(actual.c_str()) == INVALID_FILE_ATTRIBUTES) return {};
    }
    ReadShellPicture(wic.Get(), actual, pixels, bitmap);
    ReadShellIcon(wic.Get(), actual, file, pixels, bitmap);
    return bitmap;
}

static void LoadFactoryImage(const std::wstring& source, int& pixels, auto& bitmap) {
    Com<IWICImagingFactory> factory = CreateWicFactory();
    if (!factory) return;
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
}

// The same icon as Load, as a device-independent WIC bitmap, for the prefetch worker.
// A packaged app's own unplated logo, scaled as AppIcons does with TaskbarLogo; false when it has none to show.
static bool ReadLogoFile(const std::wstring& logo, int pixels, Com<IWICBitmap>& bitmap) {
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICImagingFactory> factory = CreateWicFactory();
    UINT w = 0, h = 0;
    if (factory && !logo.empty() &&
        SUCCEEDED(factory->CreateDecoderFromFilename(logo.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.Put())) &&
        SUCCEEDED(decoder->GetFrame(0, frame.Put())) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h) {
        // TaskbarLogo decodes at 160 px wide (DecodePixelWidth); the theme samples that picture, not the file.
        Com<IWICBitmapScaler> scaler;
        UINT sw = std::min(w, UINT(std::max(160, pixels)));
        UINT sh = std::max(1u, UINT((unsigned long long)h * sw / w));
        if (SUCCEEDED(factory->CreateBitmapScaler(scaler.Put())) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), sw, sh, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(factory->CreateBitmapFromSource(scaler.Get(), WICBitmapCacheOnLoad, bitmap.Put())) &&
            VisiblePixels(factory.Get(), bitmap.Get()))
            return true;
    }
    bitmap = {};
    return false;
}

static bool ReadPackageLogo(const std::wstring& source, int pixels, Com<IWICBitmap>& bitmap, std::wstring& backingPath) {
    std::wstring logo = PackageLogoFile(source.substr(17), std::max(160, pixels));
    if (ReadLogoFile(logo, pixels, bitmap)) {
        backingPath = std::move(logo);
        return true;
    }
    return false;
}

static bool ReadPackageFallbackLogo(const std::wstring& source, int pixels, Com<IWICBitmap>& bitmap, std::wstring& backingPath) {
    std::wstring logo = PackageLogoFallbackFile(source.substr(17), std::max(160, pixels));
    if (ReadLogoFile(logo, pixels, bitmap)) {
        backingPath = std::move(logo);
        return true;
    }
    return false;
}

Com<IWICBitmap> LoadRaw(const std::wstring& source, int pixels, std::wstring& backingPath) {
    Com<IWICBitmap> bitmap;
    // A packaged app: its own unplated logo first, as AppIcons does with TaskbarLogo before the shell icon.
    if (source.rfind(L"shell:AppsFolder\\", 0) == 0 && source.find(L'!') != std::wstring::npos) {
        if (ReadPackageLogo(source, pixels, bitmap, backingPath)) return bitmap;
        std::wstring appId = source.substr(17);
        std::wstring folder = PackageFolder(appId.substr(0, appId.find(L'!')));
        if (!folder.empty()) {
            if (folder.back() != L'\\') folder += L'\\';
            backingPath = folder + L"AppxManifest.xml";
        }
        auto decoded = DecodeIconBitmap(source, pixels, bitmap, backingPath);
        if (decoded) {
            auto factory = CreateWicFactory();
            if (factory && VisiblePixels(factory.Get(), decoded.Get())) return decoded;
        }
        if (ReadPackageFallbackLogo(source, pixels, bitmap, backingPath)) return bitmap;
        return {};
    }
    // a picture file (an album cover): decoded as a picture, its middle square scaled to the size, not the file type's icon.
    {
        const auto dot = source.find_last_of(L'.');
        std::wstring extension = dot == std::wstring::npos ? L"" : source.substr(dot);
        for (auto& c : extension) c = wchar_t(towlower(c));
        if (extension == L".jpg" || extension == L".jpeg" || extension == L".png" || extension == L".webp" || extension == L".bmp" || extension == L".cover") {
            LoadFactoryImage(source, pixels, bitmap);
            backingPath = source;
            return bitmap;
        }
    }
    auto decoded = DecodeIconBitmap(source, pixels, bitmap, backingPath);
    if (decoded) {
        auto factory = CreateWicFactory();
        if (!factory || !VisiblePixels(factory.Get(), decoded.Get())) return {};
    }
    return decoded;
}

icon_loader::DecodedIcon LoadWithStamp(const std::wstring& source, int pixels) {
    icon_loader::DecodedIcon out;
    out.bitmap = TrimIconPadding(LoadRaw(source, pixels, out.backingPath));
    if (!out.backingPath.empty()) FileStamp(out.backingPath, out.mtime, out.fileSize);
    return out;
}

}  // namespace

static Com<IWICBitmap> MeasureIconPadding(auto& source, UINT& w, UINT& h, auto& wic, auto& from) {
    Com<IWICFormatConverter> converter;
    std::vector<BYTE> pixels(size_t(w) * h * 4);
    if (FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(from.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
        FAILED(converter->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data())))
        return source;
    int left = 0, top = 0, right = 0, bottom = 0;
    if (!otb_icon_trim_bounds(pixels.data(), int(w), int(h), &left, &top, &right, &bottom))
        return source;
    int cw = right - left + 1, ch = bottom - top + 1;
    Com<IWICBitmap> cut;
    if (FAILED(wic->CreateBitmapFromMemory(UINT(cw), UINT(ch), GUID_WICPixelFormat32bppPBGRA, w * 4, UINT(pixels.size() - (size_t(top) * w + left) * 4),
                                           pixels.data() + (size_t(top) * w + left) * 4, cut.Put())))
        return source;
    return cut;
}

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
    return MeasureIconPadding(source, w, h, wic, from);
}

void Icons::Prefetch(const std::vector<std::pair<std::wstring, int>>& wanted) {
    for (const auto& [source, pixels] : wanted)
        if (!source.empty())
            icon_loader::Prefetch(source, pixels);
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

icon_loader::DecodedIcon Icons::OriginalWithStamp(const std::wstring& source, int pixels) {
    // A path saved in an AppID slot is not a shell namespace identifier.
    if (source.rfind(L"shell:AppsFolder\\", 0) == 0 && source.size() > 19 && source[18] == L':' && source[19] == L'\\')
        return LoadWithStamp(source.substr(17), pixels);
    // an app known only by its program's name ("shell:AppsFolder\\whale.exe", as some browsers name
    // themselves to media and notifications): the icon of that program while it runs, else of the name itself.
    {
        std::wstring leaf = source.rfind(L"shell:AppsFolder\\", 0) == 0 ? source.substr(17) : source;
        if (leaf.size() > 4 && leaf.find(L'\\') == std::wstring::npos && _wcsicmp(leaf.c_str() + leaf.size() - 4, L".exe") == 0) {
            std::wstring path = RunningProgram(leaf);
            if (!path.empty()) {
                auto app = LoadWithStamp(path, pixels);
                if (app.bitmap) return app;
            }
        }
    }
    return LoadWithStamp(source, pixels);
}

Com<IWICBitmap> Icons::Original(const std::wstring& source, int pixels) {
    return OriginalWithStamp(source, pixels).bitmap;
}

ID2D1Bitmap * Icons::FindCachedBitmap(const std::wstring& source, auto& cacheKey, auto& cache, auto& bitmap,
                                      const icon_loader::DecodedIcon* decoded) {
    // A missing source at sign-in must not penalize all sizes and future sessions.
    auto& entry = cache[std::move(cacheKey)];
    if (!bitmap && !entry.misses) Log("icons", "no icon for " + Narrow(source));
    entry.misses = bitmap ? 0 : std::min(5, entry.misses + 1);
    const ULONGLONG wait = 500ULL << entry.misses;
    entry.bitmap = std::move(bitmap);
    entry.retry = entry.bitmap ? 0 : GetTickCount64() + wait;
    entry.lastUsed = entry.checkedAt = GetTickCount64();
    entry.mtime = {};
    entry.fileSize = 0;
    entry.linkMtime = {};
    entry.linkSize = 0;
    entry.windowIcon = nullptr;
    entry.stale = entry.told = false;
    entry.refreshing = false;
    entry.resolvedPath.clear();
    if (source.rfind(L"window:", 0) == 0) {
        HWND w = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(std::wcstoull(source.c_str() + 7, nullptr, 16)));
        entry.windowIcon = QueryWindowIconHandle(w);
    } else if (decoded && !decoded->backingPath.empty()) {
        entry.resolvedPath = decoded->backingPath;
        entry.mtime = decoded->mtime;
        entry.fileSize = decoded->fileSize;
    } else if (source.rfind(L"shell:", 0) != 0) {
        entry.resolvedPath = ResolveFreshSource(ExpandEnv(source));
        FileStamp(entry.resolvedPath, entry.mtime, entry.fileSize);
    }
    if (source.rfind(L"shell:", 0) != 0 && HasExtension(source, L".lnk") && _wcsicmp(source.c_str(), entry.resolvedPath.c_str()) != 0) {
        FileStamp(source, entry.linkMtime, entry.linkSize);
    }
    return entry.bitmap.Get();
}

namespace {
bool EntryIsStale(const std::wstring& source, CachedIcon& entry, ULONGLONG now) {
    if (!entry.bitmap) return false;
    if (source.rfind(L"window:", 0) == 0) {
        if (now - entry.checkedAt < 1500) return false;
        entry.checkedAt = now;
        HWND w = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(std::wcstoull(source.c_str() + 7, nullptr, 16)));
        if (!IsWindow(w)) return true;
        HICON current = QueryWindowIconHandle(w);
        return current && current != entry.windowIcon;
    }
    if (source.rfind(L"shell:AppsFolder\\", 0) == 0 && source.find(L'!') != std::wstring::npos) {
        if (now - entry.checkedAt < 5000) return false;
        entry.checkedAt = now;
        std::wstring appId = source.substr(17);
        std::wstring folder = PackageFolder(appId.substr(0, appId.find(L'!')));
        if (!folder.empty()) {
            if (folder.back() != L'\\') folder += L'\\';
            if (entry.resolvedPath.empty() || _wcsnicmp(entry.resolvedPath.c_str(), folder.c_str(), folder.size()) != 0) return true;
        }
        if (!entry.resolvedPath.empty()) {
            FILETIME ft{};
            ULONGLONG sz = 0;
            if (!FileStamp(entry.resolvedPath, ft, sz) || !SameTime(ft, entry.mtime) || sz != entry.fileSize) return true;
        }
        return false;
    }
    if (source.rfind(L"shell:AppsFolder\\", 0) == 0) {
        if (now - entry.checkedAt < 4000) return false;
        entry.checkedAt = now;
        if (entry.resolvedPath.empty()) return false;
        std::wstring latest = ResolveFreshSource(entry.resolvedPath);
        if (latest != entry.resolvedPath) return true;
        FILETIME ft{};
        ULONGLONG sz = 0;
        if (!FileStamp(latest, ft, sz)) return entry.fileSize != 0;
        return !SameTime(ft, entry.mtime) || sz != entry.fileSize;
    }
    if (source.rfind(L"shell:", 0) != 0) {
        if (now - entry.checkedAt < 4000) return false;
        entry.checkedAt = now;
        if (entry.linkSize != 0 && HasExtension(source, L".lnk")) {
            FILETIME lft{};
            ULONGLONG lsz = 0;
            if (!FileStamp(source, lft, lsz) || !SameTime(lft, entry.linkMtime) || lsz != entry.linkSize) return true;
        }
        std::wstring target = entry.resolvedPath.empty() ? source : entry.resolvedPath;
        std::wstring latest = ResolveFreshSource(target);
        if (latest != target) return true;
        FILETIME ft{};
        ULONGLONG sz = 0;
        if (!FileStamp(latest, ft, sz)) return entry.fileSize != 0;
        return !SameTime(ft, entry.mtime) || sz != entry.fileSize;
    }
    return false;
}
}  // namespace

// True when the kept picture answers the request; otherwise the entry is marked as being read again.
static bool AnswersFromCache(const std::wstring& source, std::map<IconKey, CachedIcon>& cache, std::map<IconKey, CachedIcon>::iterator found, Com<ID2D1Bitmap>& previous) {
    if (found != cache.end()) {
        const ULONGLONG now = GetTickCount64();
        found->second.lastUsed = now;
        const bool becameStale = EntryIsStale(source, found->second, now);
        if (becameStale) icon_loader::Invalidate(source);
        if (found->second.stale || found->second.refreshing || becameStale) {
            previous = found->second.bitmap;
            found->second.stale = found->second.told = false;
            found->second.refreshing = true;
            found->second.checkedAt = now;
        } else if (found->second.bitmap || now < found->second.retry) {
            return true;
        } else {
            found->second.refreshing = true;
        }
    }
    return false;
}

ID2D1Bitmap* Icons::Get(ID2D1DeviceContext* context, const std::wstring& source, int pixels, const std::wstring& identity,
                        bool themed, HWND notify) {
    if (source.empty())
        return nullptr;
    std::wstring who = !identity.empty() ? identity : source.rfind(L"shell:AppsFolder\\", 0) == 0 ? source.substr(17) : source;
    std::wstring normalized = themed ? who : L"";
    std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](wchar_t value) { return wchar_t(std::towlower(value)); });
    IconKey cacheKey{source, pixels, std::move(normalized), themed};
    auto& cache = Cache();
    auto found = cache.find(cacheKey);
    Com<ID2D1Bitmap> previous;
    if (AnswersFromCache(source, cache, found, previous)) return found->second.bitmap.Get();
    icon_loader::DecodedIcon decoded;
    if (!icon_loader::Take(source, pixels, false, notify, decoded)) {
        if (notify)
            return previous.Get();
        decoded = OriginalWithStamp(source, pixels);
    } else if (!decoded.bitmap && !notify) {
        // If an earlier async prefetch failed transiently, retry synchronously once on the UI thread.
        decoded = OriginalWithStamp(source, pixels);
    }
    Com<ID2D1Bitmap> bitmap;
    if (decoded.bitmap) {
        // The C# AppIcons.Visual runs every icon through the squircle theme when the option is on.
        if (squircle < 0) squircle = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["SquircleIcons"].Bool(false) ? 1 : 0;
        bitmap = themed ? iconshape::Theme(context, decoded.bitmap.Get(), pixels, who, squircle == 1) : FromWic(context, decoded.bitmap.Get());
    }
    // Never replace a previously valid icon with a blank slot if reload transiently failed.
    if (!bitmap && previous) {
        bitmap = std::move(previous);
    }
    return FindCachedBitmap(source, cacheKey, cache, bitmap, &decoded);
}

namespace {
using ThumbnailKey = std::pair<std::wstring, int>;
std::map<ThumbnailKey, Com<ID2D1Bitmap>> thumbnails;
std::deque<ThumbnailKey> thumbnailOrder;
}

ID2D1Bitmap* Icons::Thumbnail(ID2D1DeviceContext* context, const std::wstring& path, int pixels, HWND notify) {
    if (path.empty())
        return nullptr;
    auto key = std::make_pair(path, pixels);
    auto found = thumbnails.find(key);
    if (found != thumbnails.end())
        return found->second.Get();
    Com<IWICBitmap> decoded;
    if (!icon_loader::Take(path, pixels, true, notify, decoded))
        return nullptr;
    if (thumbnails.size() >= 64) {
        thumbnails.erase(thumbnailOrder.front());
        thumbnailOrder.pop_front();
    }
    thumbnailOrder.push_back(key);
    auto& bitmap = thumbnails[std::move(key)];
    if (decoded)
        bitmap = FromWic(context, decoded.Get());
    return bitmap.Get();
}

ID2D1Bitmap* Icons::Stock(ID2D1DeviceContext* context, bool document) {
    auto& entry = Cache()[IconKey{document ? L"shell:stock-document" : L"shell:stock-app", 0, L"", false}];
    if (!entry.bitmap) {
        Com<IWICBitmap> bitmap;
        auto wic = CreateWicFactory();
        HICON icon = LoadIconW(nullptr, IDI_APPLICATION);
        SHSTOCKICONINFO info{sizeof(info)};
        if (document && SUCCEEDED(SHGetStockIconInfo(SIID_DOCNOASSOC, SHGSI_ICON | SHGSI_LARGEICON, &info)))
            icon = info.hIcon;
        if (wic && icon && SUCCEEDED(wic->CreateBitmapFromHICON(icon, bitmap.Put())))
            entry.bitmap = FromWic(context, bitmap.Get());
        if (info.hIcon) DestroyIcon(info.hIcon);
    }
    return entry.bitmap.Get();
}

ID2D1Bitmap* Icons::Tile(ID2D1DeviceContext* context, const StartTile& tile, int pixels, HWND notify) {
    const auto source = tile.IconSource();
    if (source.empty() && tile.name.empty()) return nullptr;
    const auto identity = tile.Identity();
    if (auto* bitmap = Get(context, source, pixels, identity, true, notify)) return bitmap;
    if (!tile.target.empty() && tile.target != source)
        if (auto* bitmap = Get(context, tile.target, pixels, identity, true, notify)) return bitmap;
    if (!tile.executable.empty() && tile.executable != source && tile.executable != tile.target)
        if (auto* bitmap = Get(context, tile.executable, pixels, identity, true, notify)) return bitmap;
    // Only the tile presenter can substitute a small folder preview. Get()
    // returns null until the requested resolution is actually ready.
    if (notify && !source.empty()) {
        auto who = identity.empty() ? (source.starts_with(L"shell:AppsFolder\\") ? source.substr(17) : source) : identity;
        std::transform(who.begin(), who.end(), who.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
        auto& cache = Cache();
        auto it = cache.lower_bound(IconKey{source, 0, L"", false});
        for (; it != cache.end() && std::get<0>(it->first) == source; ++it) {
            if (it->second.bitmap && !it->second.stale && std::get<2>(it->first) == who && std::get<3>(it->first))
                return it->second.bitmap.Get();
        }
    }
    return Stock(context);
}

namespace {
void RetireOldIcons(size_t limit, size_t budget) {
    auto& cache = Cache();
    if (cache.size() <= limit) {
        size_t bytes = 0;
        for (const auto& entry : cache) {
            if (!entry.second.bitmap) continue;
            const auto size = entry.second.bitmap->GetPixelSize();
            bytes += size_t(size.width) * size.height * 4;
        }
        if (bytes <= budget) return;
    }
    using Iterator = decltype(cache.begin());
    struct Candidate {
        Iterator entry;
        size_t bytes;
    };
    size_t total = 0;
    std::vector<Candidate> oldest;
    for (auto it = cache.begin(); it != cache.end(); ++it) {
        const auto& item = it->second;
        if (std::get<0>(it->first).starts_with(L"shell:stock-")) continue;
        const auto size = item.bitmap ? item.bitmap->GetPixelSize() : D2D1_SIZE_U{};
        const auto bytes = size_t(size.width) * size.height * 4;
        total += bytes;
        oldest.push_back({it, bytes});
    }
    if (total <= budget && cache.size() <= limit) return;
    std::sort(oldest.begin(), oldest.end(), [](const auto& a, const auto& b) {
        return a.entry->second.lastUsed < b.entry->second.lastUsed;
    });
    for (const auto& item : oldest) {
        if (total <= budget && cache.size() <= limit) break;
        total -= item.bytes;
        cache.erase(item.entry);
    }
}
}  // namespace

void Icons::ReleaseIdle() {
    RetireOldIcons(160, 8 * 1024 * 1024);
    thumbnails.clear();
    thumbnailOrder.clear();
}

void Icons::Clear() {
    live_view::ClearAppearance();
    squircle = -1;
    Cache().clear();
    iconshape::Release();
    icon_loader::Clear();
    thumbnails.clear();
    thumbnailOrder.clear();
}

void Icons::InvalidateWindow(HWND window) {
    if (!window) return;
    wchar_t prefix[32];
    swprintf(prefix, 32, L"window:%llx", static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(window)));
    const bool alive = IsWindow(window) != FALSE;
    HICON current = nullptr;
    auto& cache = Cache();
    for (auto it = cache.begin(); it != cache.end();) {
        if (_wcsicmp(std::get<0>(it->first).c_str(), prefix) == 0) {
            if (!alive) {
                it = cache.erase(it);
                continue;
            }
            if (GetTickCount64() - it->second.checkedAt < 250) {
                ++it;
                continue;
            }
            it->second.checkedAt = GetTickCount64();
            if (!current) current = QueryWindowIconHandle(window);
            if (current && current != it->second.windowIcon) {
                it->second.stale = true;
            }
        }
        ++it;
    }
}

void Icons::InvalidateSource(const std::wstring& source) {
    if (source.empty()) return;
    icon_loader::Invalidate(source);
    auto& cache = Cache();
    for (auto& [key, entry] : cache) {
        const auto& keySource = std::get<0>(key);
        if (_wcsicmp(keySource.c_str(), source.c_str()) == 0 ||
            (!entry.resolvedPath.empty() && _wcsicmp(entry.resolvedPath.c_str(), source.c_str()) == 0)) {
            entry.stale = true;
            entry.retry = 0;
            entry.misses = 0;
        }
    }
}

bool Icons::MarkAppIconsStale() {
    auto& cache = Cache();
    bool marked = false;
    for (auto& [key, entry] : cache) {
        const auto& src = std::get<0>(key);
        if (src.starts_with(L"shell:stock-")) continue;
        if (!entry.bitmap) {
            entry.retry = 0;
            entry.misses = 0;
            marked = true;
            continue;
        }
        const bool isApp = src.starts_with(L"shell:AppsFolder\\") ||
                           (IsLocalFixedPath(src) && (HasExtension(src, L".exe") || HasExtension(src, L".lnk") || HasExtension(src, L".ico")));
        if (isApp) {
            entry.stale = true;
            marked = true;
        }
    }
    if (marked) icon_loader::InvalidateAll();
    return marked;
}

bool Icons::HasPendingRetry() {
    for (const auto& [key, entry] : Cache()) {
        if (!entry.bitmap && entry.retry != 0 && !entry.refreshing) return true;
    }
    return false;
}

std::wstring Icons::ResolveUpdatedPath(const std::wstring& path) { return ResolveFreshSource(path); }

bool Icons::RefreshStale() {
    // A long-running session can visit thousands of paths without closing a panel.
    if (Cache().size() > 512) RetireOldIcons(384, 24 * 1024 * 1024);
    ULONGLONG now = GetTickCount64();
    auto& cache = Cache();
    bool marked = false;
    for (auto& [key, entry] : cache) {
        // File and package stamps are checked on use. A shell broadcast must
        // not synchronously walk every document and network path ever shown.
        if (!entry.bitmap && entry.retry && now >= entry.retry && !entry.refreshing) {
            entry.retry = 0;
            marked = true;
        }
        if (entry.stale || (std::get<0>(key).starts_with(L"window:") && EntryIsStale(std::get<0>(key), entry, now))) {
            entry.stale = true;
            // Only a drawing reads it again, and the icon of a closed window or of a panel that is gone gets none:
            // told at every look, the dock would be drawn every few seconds for as long as the app runs.
            marked = marked || !entry.told;
            entry.told = true;
        }
    }
    return marked;
}

ULONG Icons::WatchShellChanges(HWND target, UINT message) {
    if (!target) return 0;
    PIDLIST_ABSOLUTE desktop = nullptr;
    if (FAILED(SHGetKnownFolderIDList(FOLDERID_Desktop, 0, nullptr, &desktop)) || !desktop) return 0;
    SHChangeNotifyEntry entry{desktop, FALSE};
    ULONG reg = SHChangeNotifyRegister(target,
                                       SHCNRF_ShellLevel | SHCNRF_InterruptLevel,
                                       SHCNE_UPDATEIMAGE | SHCNE_ASSOCCHANGED,
                                       message, 1, &entry);
    CoTaskMemFree(desktop);
    return reg;
}

void Icons::UnwatchShellChanges(ULONG id) {
    if (id) SHChangeNotifyDeregister(id);
}

}  // namespace otb
