#include "ui/Refraction.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "core/Json.h"
#include "core/RustCore.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "ui/Style.h"

namespace otb {

namespace {

// Prism "menu" preset, in dp.
constexpr double kRefraction = 17, kOuterRefraction = 12;

// The screen in `area` (screen pixels), top-down BGRX.
bool Read(const RECT& area, std::vector<uint32_t>& pixels) {
    int width = area.right - area.left, height = area.bottom - area.top;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool read = false;
    if (bitmap && bits) {
        HGDIOBJ old = SelectObject(memory, bitmap);
        read = BitBlt(memory, 0, 0, width, height, screen, area.left, area.top, SRCCOPY | CAPTUREBLT) != FALSE;
        GdiFlush();
        if (read) pixels.assign(static_cast<uint32_t*>(bits), static_cast<uint32_t*>(bits) + size_t(width) * height);
        SelectObject(memory, old);
    }
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return read;
}

}  // namespace

bool refraction::Enabled() {
    float blur = 0, saturation = 1;
    if (!style::Glass95() || style::Light() || !style::LiquidBackdrop(false, blur, saturation)) return false;
    return Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["LiquidRefraction"].Bool(false);
}

Com<IWICBitmap> refraction::Still(const RECT& surface, float radius, float scale, bool dark, bool rim) {
    Com<IWICBitmap> result;
    int w = surface.right - surface.left, h = surface.bottom - surface.top;
    if (w < 40 || h < 40 || int64_t(w) * h > 1500000) return result;
    int margin = int(std::ceil((kRefraction + kOuterRefraction + 2) * scale));
    RECT virtualScreen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    virtualScreen.right = virtualScreen.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    virtualScreen.bottom = virtualScreen.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    RECT wanted{surface.left - margin, surface.top - margin, surface.right + margin, surface.bottom + margin}, area{};
    if (!IntersectRect(&area, &wanted, &virtualScreen)) return result;
    int aw = area.right - area.left, ah = area.bottom - area.top;
    std::vector<uint32_t> screen;
    if (!Read(area, screen)) return result;
    int soft = std::max(1, int(std::lround(2 * scale)));
    std::vector<uint8_t> output(size_t(w) * h * 4, 0);
    otb_refraction_render(screen.data(), aw, ah, surface.left - area.left, surface.top - area.top, w, h, radius, scale,
                          dark ? 1 : 0, rim ? 1 : 0, soft, output.data());
    Graphics::Instance().Wic()->CreateBitmapFromMemory(UINT(w), UINT(h), GUID_WICPixelFormat32bppPBGRA, UINT(w) * 4,
                                                       UINT(output.size()), output.data(), result.Put());
    return result;
}

void refraction::Draw(ID2D1DeviceContext* context, IWICBitmap* still, const D2D1_RECT_F& box) {
    if (!still) return;
    Com<ID2D1Bitmap> bitmap;
    if (FAILED(context->CreateBitmapFromWicBitmap(still, nullptr, reinterpret_cast<ID2D1Bitmap1**>(bitmap.Put())))) return;
    context->DrawBitmap(bitmap.Get(), box, 1, D2D1_INTERPOLATION_MODE_LINEAR);
}

}  // namespace otb
