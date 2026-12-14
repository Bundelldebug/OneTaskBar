#include "desktop/Wallpaper.h"

#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <vector>

#include "core/Log.h"

namespace otb {

namespace {

static void FindWallpaperPath(const RECT& monitor, COLORREF& background, auto& position, std::wstring& path, auto& desktop) {
    UINT count = 0;
    desktop->GetMonitorDevicePathCount(&count);
    long long best = -1;
    for (UINT i = 0; i < count; ++i) {
        LPWSTR id = nullptr;
        RECT bounds{};
        if (FAILED(desktop->GetMonitorDevicePathAt(i, &id))) continue;
        if (SUCCEEDED(desktop->GetMonitorRECT(id, &bounds))) {
            long long area = (long long)std::max(0L, std::min(monitor.right, bounds.right) - std::max(monitor.left, bounds.left)) *
                             std::max(0L, std::min(monitor.bottom, bounds.bottom) - std::max(monitor.top, bounds.top));
            LPWSTR file = nullptr;
            if (area > best && SUCCEEDED(desktop->GetWallpaper(id, &file)) && file && *file) {
                best = area;
                path = file;
            }
            CoTaskMemFree(file);
        }
        CoTaskMemFree(id);
    }
    if (path.empty()) {
        LPWSTR any = nullptr;
        if (SUCCEEDED(desktop->GetWallpaper(nullptr, &any)) && any) path = any;
        CoTaskMemFree(any);
    }
    desktop->GetBackgroundColor(&background);
    desktop->GetPosition(&position);
}

std::wstring FilePath(const RECT& monitor, COLORREF& background, DESKTOP_WALLPAPER_POSITION& position) {
    // DesktopWallpaper.CurrentFile: the monitor sharing most of `monitor` that has a picture of its own, else the one
    // picture for all monitors; then the classic setting; then TranscodedWallpaper.
    std::wstring path;
    background = RGB(0, 0, 0);
    position = DWPOS_FILL;
    Com<IDesktopWallpaper> desktop;
    if (SUCCEEDED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, __uuidof(IDesktopWallpaper), desktop.PutVoid()))) {
        FindWallpaperPath(monitor, background, position, path, desktop);
    }
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        wchar_t classic[MAX_PATH] = L"";
        if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, classic, 0) && GetFileAttributesW(classic) != INVALID_FILE_ATTRIBUTES) path = classic;
    }
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        PWSTR roaming = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
            std::wstring cached = std::wstring(roaming) + L"\\Microsoft\\Windows\\Themes\\TranscodedWallpaper";
            if (GetFileAttributesW(cached.c_str()) != INVALID_FILE_ATTRIBUTES) path = cached;
        }
        CoTaskMemFree(roaming);
    }
    return path;
}

}  // namespace

void Wallpaper::ScaleWallpaper(auto& position, UINT& cw, UINT& ch, auto& canvas, auto& wic, auto& frame) {
    UINT iw = 0, ih = 0;
    frame->GetSize(&iw, &ih);
    if (iw && ih) {
        // The picture's size on the canvas by the position mode (tile and span are taken as fill).
        double sx = double(cw) / iw, sy = double(ch) / ih, scale;
        if (position == DWPOS_FIT) scale = std::min(sx, sy);
        else if (position == DWPOS_CENTER) scale = .5;
        else scale = std::max(sx, sy);
        UINT tw = std::max(1u, UINT(iw * (position == DWPOS_STRETCH ? sx : scale) + .5)), th = std::max(1u, UINT(ih * (position == DWPOS_STRETCH ? sy : scale) + .5));
        Com<IWICBitmapScaler> scaler;
        Com<IWICFormatConverter> converter;
        if (SUCCEEDED(wic->CreateBitmapScaler(scaler.Put())) && SUCCEEDED(scaler->Initialize(frame.Get(), tw, th, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(wic->CreateFormatConverter(converter.Put())) &&
            SUCCEEDED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
            // Centred: the part of the scaled picture that falls on the canvas.
            int ox = (int(cw) - int(tw)) / 2, oy = (int(ch) - int(th)) / 2;
            int fromX = std::max(0, -ox), fromY = std::max(0, -oy), toX = std::max(0, ox), toY = std::max(0, oy);
            int copyW = std::min<int>(tw - fromX, cw - toX), copyH = std::min<int>(th - fromY, ch - toY);
            if (copyW > 0 && copyH > 0) {
                std::vector<BYTE> part(size_t(copyW) * copyH * 4);
                WICRect area{fromX, fromY, copyW, copyH};
                if (SUCCEEDED(converter->CopyPixels(&area, copyW * 4, UINT(part.size()), part.data())))
                    for (int y = 0; y < copyH; ++y) {
                        BYTE* row = canvas.data() + (size_t(toY + y) * cw + toX) * 4;
                        const BYTE* src = part.data() + size_t(y) * copyW * 4;
                        for (int x = 0; x < copyW * 4; x += 4) {
                            // Over the background colour (the picture may have transparency).
                            int a = src[x + 3];
                            for (int c = 0; c < 3; ++c) row[x + c] = BYTE(src[x + c] + row[x + c] * (255 - a) / 255);
                            row[x + 3] = 255;
                        }
                    }
            }
        }
    }
}

void Wallpaper::ComposeBackground(COLORREF& background, auto& canvas) {
    for (size_t i = 0; i < canvas.size(); i += 4) {
        canvas[i] = GetBValue(background);
        canvas[i + 1] = GetGValue(background);
        canvas[i + 2] = GetRValue(background);
        canvas[i + 3] = 255;
    }
}

Wallpaper Wallpaper::Read(const RECT& monitor) {
    Wallpaper result;
    result.width = monitor.right - monitor.left;
    result.height = monitor.bottom - monitor.top;
    COLORREF background;
    DESKTOP_WALLPAPER_POSITION position;
    std::wstring path = FilePath(monitor, background, position);
    // The canvas: half the monitor, the background colour under the picture.
    UINT cw = std::max(1, result.width / 2), ch = std::max(1, result.height / 2);
    std::vector<BYTE> canvas(size_t(cw) * ch * 4);
    ComposeBackground(background, canvas);
    Com<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid()))) return result;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    if (!path.empty() && SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) &&
        SUCCEEDED(decoder->GetFrame(0, frame.Put()))) {
        ScaleWallpaper(position, cw, ch, canvas, wic, frame);
    }
    // TileScheme.FromWallpaper: the average of the whole picture.
    unsigned long long r = 0, g = 0, b = 0, n = 0;
    for (size_t i = 0; i < canvas.size(); i += 4 * 7) {
        b += canvas[i];
        g += canvas[i + 1];
        r += canvas[i + 2];
        ++n;
    }
    if (n) result.average = RGB(BYTE(r / n), BYTE(g / n), BYTE(b / n));
    Com<IWICBitmap> made;
    if (SUCCEEDED(wic->CreateBitmapFromMemory(cw, ch, GUID_WICPixelFormat32bppPBGRA, cw * 4, UINT(canvas.size()), canvas.data(), made.Put()))) {
        made->AddRef();
        result.picture = Com<IWICBitmapSource>(made.Get());
        result.valid = true;
    }
    return result;
}

}  // namespace otb
