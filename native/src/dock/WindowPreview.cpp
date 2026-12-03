#include "dock/WindowPreview.h"
#include "shell/AdminSupport.h"
#include "dock/PopupPlacement.h"
#include "ui/Style.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "shell/AppWindows.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Readability.h"

namespace otb {

namespace {

constexpr UINT kOutsidePress = WM_APP + 121;
constexpr UINT_PTR kShowTimer = 1, kHideTimer = 2, kRefreshTimer = 3, kRebuildTimer = 4;
constexpr float kHeight = 255, kRadius = 8;

std::wstring Title(HWND window) {
    wchar_t text[512] = L"";
    GetWindowTextW(window, text, 512);
    return text;
}

}  // namespace

WindowPreviews::WindowPreviews() : surface(L"One TaskBar · 창 미리보기", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
}

WindowPreviews::~WindowPreviews() { Release(); }

void WindowPreviews::Enter(const std::wstring& appKey, const std::wstring& appName, const std::vector<HWND>& windows, const RECT& button) {
    KillTimer(surface.Handle(), kHideTimer);
    KillTimer(surface.Handle(), kShowTimer);
    if (windows.empty()) {
        Close();
        return;
    }
    key = appKey;
    name = appName;
    sources = windows;
    anchor = button;
    if (surface.Visible() && shownKey == key) return;
    SetTimer(surface.Handle(), kShowTimer, 280, nullptr);
}

void WindowPreviews::Leave() {
    KillTimer(surface.Handle(), kShowTimer);
    SetTimer(surface.Handle(), kHideTimer, 180, nullptr);
}

void WindowPreviews::Close() {
    outside.Disarm();
    KillTimer(surface.Handle(), kShowTimer);
    KillTimer(surface.Handle(), kHideTimer);
    KillTimer(surface.Handle(), kRefreshTimer);
    Release();
    tiles.clear();
    shownKey.clear();
    if (surface.Visible()) surface.Hide();
}

void WindowPreviews::ProbeShow(const std::wstring& appName, const std::vector<HWND>& windows, const RECT& button) {
    key = L"#probe";
    name = appName;
    sources = windows;
    anchor = button;
    Open();
}

void WindowPreviews::Open() {
    Release();
    sources.erase(std::remove_if(sources.begin(), sources.end(), [](HWND window) { return !IsWindow(window); }), sources.end());
    if (sources.empty()) {
        Close();
        return;
    }
    shownKey = key;
    page = 0;
    // Placed beside the button (DockGeometry.Beside: above it, 12 apart, kept in the work area); Rebuild sizes the tiles.
    Rebuild();
    SetTimer(surface.Handle(), kRefreshTimer, 700, nullptr);
}

void WindowPreviews::Rebuild() {
    Release();
    tiles.clear();
    sources.erase(std::remove_if(sources.begin(), sources.end(), [](HWND window) { return !IsWindow(window); }), sources.end());
    if (sources.empty()) {
        Close();
        return;
    }
    {
        // no limit of three. Every window gets a tile, 300 wide while they fit and narrower (down to 150) to
        // keep them all in one row; only a screen too small even for that still pages with the arrows.
        HMONITOR screen = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO work{sizeof(work)};
        GetMonitorInfoW(screen, &work);
        surface.UseMonitorDpi(screen);
        float available = (work.rcWork.right - work.rcWork.left - 24) / surface.Scale() - 24;
        int count = int(sources.size());
        int fit = std::max(1, int(std::floor(available / (150 + 8))));
        pageSize = std::clamp(count, 1, fit);
        tileWidth = std::clamp(available / float(pageSize) - 8, 100.f, 300.f);
    }
    pages = std::max(1, int((sources.size() + pageSize - 1) / pageSize));
    page = std::clamp(page, 0, pages - 1);
    // Margin 12,9,12,12; the title row 22 high with 7 below; tiles 4 apart each side, each a 26 title row over the image.
    float left = 12, top = 9 + 22 + 7;
    for (size_t i = size_t(page) * pageSize; i < sources.size() && i < size_t(page + 1) * pageSize; ++i) {
        Tile tile;
        tile.source = sources[i];
        tile.title = Title(sources[i]);
        if (tile.title.empty()) tile.title = name;
        float x = left + 4;
        tile.box = D2D1::RectF(x, top, x + tileWidth, kHeight - 12);
        tile.close = D2D1::RectF(tile.box.right - 24, top + 1, tile.box.right, top + 25);
        tile.image = D2D1::RectF(x + 4, top + 26 + 4, x + tileWidth - 4, kHeight - 12 - 4);
        tiles.push_back(tile);
        left += tileWidth + 8;
    }
    // With several pages the width stays that of a full page, so the popup does not shrink from under the pointer.
    width = 24 + float(pages > 1 ? pageSize : int(tiles.size())) * (tileWidth + 8);
    back = D2D1::RectF(width - 12 - 3 - 60, 9, width - 12 - 3 - 30, 9 + 26);
    next = D2D1::RectF(width - 12 - 3 - 30, 9, width - 12 - 3, 9 + 26);
    HMONITOR monitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    surface.UseMonitorDpi(monitor);
    float scale = surface.Scale();
    int pw = int(std::lround(width * scale)), ph = int(std::lround(kHeight * scale));
    RECT placed = DockBeside(anchor, pw, ph, info.rcWork, style::dockEdge, int(std::lround(12 * scale)));
    surface.Place(placed.left, placed.top, pw, ph);
    D2D1_RECT_F shape = D2D1::RectF(0, 0, width, kHeight);
    int legibility = readability::At(surface.Handle(), surface.Scale());
    // Moving on to the next app's windows does not start the entrance again.
    if (!surface.Visible()) {
        arrival.Begin([this, shape, legibility] {
            arrival.Glass(surface, shape, kRadius, legibility);
            Render();
            UpdateThumbnails();
        });
    }
    arrival.Glass(surface, shape, kRadius, legibility);
    surface.SetPlateOpacity(1);
    surface.SetBackdropOpacity(1);
    surface.SetContentMotion(1, 1, .5f, 1, 0);
    Render();
    if (!surface.Visible()) surface.Show();
    outside.Arm(surface.Handle(), kOutsidePress);
    for (auto& tile : tiles)
        if (FAILED(DwmRegisterThumbnail(surface.Handle(), tile.source, &tile.thumbnail))) tile.thumbnail = nullptr;
    UpdateThumbnails();
}

void WindowPreviews::Release() {
    for (auto& tile : tiles)
        if (tile.thumbnail) {
            DwmUnregisterThumbnail(tile.thumbnail);
            tile.thumbnail = nullptr;
        }
}

void WindowPreviews::UpdateThumbnails() {
    float scale = surface.Scale();
    for (auto& tile : tiles) {
        if (!tile.thumbnail) continue;
        SIZE size{};
        if (FAILED(DwmQueryThumbnailSourceSize(tile.thumbnail, &size)) || size.cx <= 0 || size.cy <= 0) continue;
        float w = tile.image.right - tile.image.left, h = tile.image.bottom - tile.image.top;
        float factor = std::min(w / size.cx, h / size.cy), fw = size.cx * factor, fh = size.cy * factor;
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_OPACITY | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
        properties.rcDestination = RECT{LONG(std::lround((tile.image.left + (w - fw) / 2) * scale)), LONG(std::lround((tile.image.top + (h - fh) / 2) * scale)),
                                        LONG(std::lround((tile.image.left + (w + fw) / 2) * scale)), LONG(std::lround((tile.image.top + (h + fh) / 2) * scale))};
        properties.opacity = BYTE(255 * (arrival.Running() ? arrival.Head() : 1.f));
        properties.fVisible = TRUE;
        properties.fSourceClientAreaOnly = TRUE;
        DwmUpdateThumbnailProperties(tile.thumbnail, &properties);
    }
}

void WindowPreviews::Render() {
    surface.Draw([&](ID2D1DeviceContext* context) {
        arrival.Content(context, D2D1::RectF(0, 0, width, kHeight), kRadius, [&] {
        context->Clear(D2D1::ColorF(0, 0, 0, 0));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(0x38 / 255.f, 0x3D / 255.f, 0x3A / 255.f), brush.Put());
        if (!brush) return;
        D2D1_COLOR_F text = material::Text();
        // The heading: the app's name (13), cut before the paging keys.
        draw::Label(context, name, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(15, 9, width - 15 - 80, 9 + 22), text, false);
        if (pages > 1) {
            auto key = [&](const D2D1_RECT_F& box, const wchar_t* glyph, bool enabled, bool hot) {
                if (hot && enabled) {
                    brush->SetColor(material::Wash(.1f));
                    context->FillRoundedRectangle(D2D1::RoundedRect(box, 8, 8), brush.Get());
                }
                draw::Label(context, glyph, 15, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, box, material::Text(enabled ? 1.f : .4f), false);
            };
            key(back, L"‹", page > 0, hoverKey == 2);
            key(next, L"›", page < pages - 1, hoverKey == 3);
        }
        for (size_t i = 0; i < tiles.size(); ++i) {
            const Tile& tile = tiles[i];
            bool hot = int(i) == hoverTile;
            if (hot) {
                brush->SetColor(material::Wash(.08f));
                context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(tile.box.left, tile.box.top + 26, tile.box.right, tile.box.bottom), 10, 10), brush.Get());
            }
            draw::Label(context, tile.title, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(tile.box.left + 5, tile.box.top + 3, tile.box.right - 31, tile.box.top + 23), text,
                        false);
            if (hot && hoverClose) {
                brush->SetColor(material::Wash(.12f));
                context->FillRoundedRectangle(D2D1::RoundedRect(tile.close, 12, 12), brush.Get());
            }
            glyphs::Draw(context, "close", text, D2D1::Point2F((tile.close.left + tile.close.right) / 2, (tile.close.top + tile.close.bottom) / 2), 12);
            brush->SetColor(D2D1::ColorF(0x38 / 255.f, 0x3D / 255.f, 0x3A / 255.f));
            context->FillRoundedRectangle(D2D1::RoundedRect(tile.image, kRadius, kRadius), brush.Get());
        }
        });
    });
}

int WindowPreviews::HitTile(float x, float y, bool& onClose) const {
    onClose = false;
    for (size_t i = 0; i < tiles.size(); ++i) {
        const Tile& tile = tiles[i];
        if (x < tile.box.left || x >= tile.box.right || y < tile.box.top || y >= tile.box.bottom) continue;
        onClose = x >= tile.close.left && x < tile.close.right && y >= tile.close.top && y < tile.close.bottom;
        return int(i);
    }
    return -1;
}

bool WindowPreviews::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    switch (message) {
    case kOutsidePress:
        Close();
        return true;
    case WM_TIMER:
        if (w == kShowTimer) {
            KillTimer(surface.Handle(), kShowTimer);
            Open();
        } else if (w == kHideTimer) {
            KillTimer(surface.Handle(), kHideTimer);
            if (!overPopup) Close();
        } else if (w == kRefreshTimer) {
            bool gone = std::any_of(sources.begin(), sources.end(), [](HWND window) { return !IsWindow(window); });
            if (gone) Rebuild();
        } else if (w == kRebuildTimer) {
            KillTimer(surface.Handle(), kRebuildTimer);
            Rebuild();
        }
        return true;
    case WM_MOUSEMOVE: {
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        overPopup = true;
        KillTimer(surface.Handle(), kHideTimer);
        bool onClose = false;
        int tile = HitTile(x, y, onClose);
        int keyHot = pages > 1 && x >= back.left && x < back.right && y >= back.top && y < back.bottom ? 2
                     : pages > 1 && x >= next.left && x < next.right && y >= next.top && y < next.bottom ? 3
                                                                                                          : 0;
        if (tile != hoverTile || onClose != hoverClose || keyHot != hoverKey) {
            hoverTile = tile;
            hoverClose = onClose;
            hoverKey = keyHot;
            Render();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking = false;
        overPopup = false;
        hoverTile = -1;
        hoverKey = 0;
        Render();
        Leave();
        return true;
    case WM_LBUTTONUP: {
        bool onClose = false;
        int tile = HitTile(x, y, onClose);
        if (tile >= 0) {
            HWND source = tiles[tile].source;
            if (onClose) {
                // CloseSource: the window is asked to close and the popup rebuilt a moment later.
                if (IsWindow(source)) admin::Close(source);
                SetTimer(surface.Handle(), kRebuildTimer, 170, nullptr);
            } else {
                if (IsWindow(source)) ActivateWindow(source);
                Close();
            }
        } else if (hoverKey == 2 && page > 0) {
            --page;
            Rebuild();
        } else if (hoverKey == 3 && page < pages - 1) {
            ++page;
            Rebuild();
        }
        result = 0;
        return true;
    }
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    default:
        return false;
    }
}

}  // namespace otb
