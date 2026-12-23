#include "dock/WindowPreview.h"
#include "shell/AdminSupport.h"
#include "dock/PopupPlacement.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "shell/AppWindows.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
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

// Queries a window's actual visual dimensions (extended frame bounds, or restored bounds if minimized)
// so preview tiles mirror each window's real aspect ratio and relative size like the Windows taskbar.
SIZE WindowPreviewDimensions(HWND window) {
    RECT rc{};
    if (IsIconic(window)) {
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (GetWindowPlacement(window, &wp)) rc = wp.rcNormalPosition;
    }
    if (IsRectEmpty(&rc)) {
        if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc))))
            GetWindowRect(window, &rc);
    }
    return SIZE{std::max<LONG>(1, rc.right - rc.left), std::max<LONG>(1, rc.bottom - rc.top)};
}

float DesiredTileWidth(SIZE src, const RECT& workArea) {
    constexpr float kImageMaxH = 171.f;
    constexpr float kMinTile = 126.f;
    constexpr float kMaxTile = 300.f;
    const float monW = std::max(640.f, float(workArea.right - workArea.left));
    const float monH = std::max(400.f, float(workArea.bottom - workArea.top));
    const float w = float(std::max<LONG>(1, src.cx));
    const float h = float(std::max<LONG>(1, src.cy));
    const float aspect = std::clamp(w / h, 0.42f, 2.2f);
    // Scale height proportionally for compact windows (e.g. Calculator, dialogs) while keeping normal/maximized windows full height.
    const float heightRatio = std::clamp(h / (monH * 0.62f), 0.58f, 1.0f);
    const float targetH = kImageMaxH * heightRatio;
    const float targetW = targetH * aspect;
    // Also respect very small window widths so tiny tools stay visually compact.
    const float widthCap = std::clamp((w / (monW * 0.50f)) * kMaxTile, kMinTile, kMaxTile);
    return std::clamp(std::min(targetW + 8.f, std::max(kMinTile, widthCap + 24.f)), kMinTile, kMaxTile);
}

}  // namespace

WindowPreviews::WindowPreviews() : surface(L"One TaskBar · 창 미리보기", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
}

WindowPreviews::~WindowPreviews() { Close(); }

void WindowPreviews::Enter(const std::wstring& appKey, const std::wstring& appName, const std::vector<HWND>& windows, const RECT& button) {
    KillTimer(surface.Handle(), kHideTimer);
    KillTimer(surface.Handle(), kShowTimer);
    if (windows.empty()) {
        Disappear();
        return;
    }
    const bool changed = sources != windows;
    key = appKey;
    name = appName;
    sources = windows;
    anchor = button;
    if (surface.Visible()) {
        const bool leaving = FrameClock::Instance().Running(&leaveKey);
        FrameClock::Instance().Stop(&leaveKey);
        leaveFade = 1;
        surface.SetPresentation(1, true);
        if (shownKey != key || leaving || changed) Open();
        else UpdateThumbnails();
        return;
    }
    SetTimer(surface.Handle(), kShowTimer, 280, nullptr);
}

void WindowPreviews::Leave() {
    KillTimer(surface.Handle(), kShowTimer);
    SetTimer(surface.Handle(), kHideTimer, 180, nullptr);
}

void WindowPreviews::Close() {
    SendClose();
    CancelMotion();
    KillTimer(surface.Handle(), kRebuildTimer);
    outside.Disarm();
    KillTimer(surface.Handle(), kShowTimer);
    KillTimer(surface.Handle(), kHideTimer);
    KillTimer(surface.Handle(), kRefreshTimer);
    Release();
    tiles.clear();
    ghosts.clear();
    priorName.clear();
    drawnName.clear();
    overPopup = tracking = false;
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
    SendClose();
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

// Natural per-tile width from each window's (or Snap Group's) real dimensions and aspect ratio.
std::vector<float> WindowPreviews::DesiredWidths(const RECT& workArea) const {
    std::vector<float> desiredWidths(sources.size() + snapGroups.size(), 260.f);
    for (size_t i = 0; i < sources.size() + snapGroups.size(); ++i) {
        if (i < sources.size()) {
            desiredWidths[i] = DesiredTileWidth(WindowPreviewDimensions(sources[i]), workArea);
        } else {
            const auto& grp = snapGroups[i - sources.size()];
            SIZE gsz{std::max<LONG>(1, grp.workArea.right - grp.workArea.left),
                     std::max<LONG>(1, grp.workArea.bottom - grp.workArea.top)};
            desiredWidths[i] = DesiredTileWidth(gsz, workArea);
        }
    }
    return desiredWidths;
}

void WindowPreviews::FillGroupTile(Tile& tile, const snap_groups::Group& grp) {
    tile.isGroup = true;
    tile.group = grp;
    std::wstring label = loc::T(L"그룹");
    std::wstring joined;
    for (const auto& m : grp.members) {
        std::wstring t = Title(m.handle);
        if (t.empty()) t = m.title;
        if (t.size() > 18) t = t.substr(0, 17) + L"…";
        if (!t.empty()) {
            if (!joined.empty()) joined += L" + ";
            joined += t;
        }
    }
    tile.title = joined.empty() ? label : (label + L" · " + joined);
    const float ww = std::max(1.f, float(grp.workArea.right - grp.workArea.left));
    const float wh = std::max(1.f, float(grp.workArea.bottom - grp.workArea.top));
    for (const auto& m : grp.members) {
        GroupPane p;
        p.source = m.handle;
        p.norm = D2D1::RectF(
            std::clamp(float(m.rect.left - grp.workArea.left) / ww, 0.f, 1.f),
            std::clamp(float(m.rect.top - grp.workArea.top) / wh, 0.f, 1.f),
            std::clamp(float(m.rect.right - grp.workArea.left) / ww, 0.f, 1.f),
            std::clamp(float(m.rect.bottom - grp.workArea.top) / wh, 0.f, 1.f));
        tile.panes.push_back(p);
    }
}

void WindowPreviews::PlaceTiles(const std::vector<float>& desiredWidths, size_t startIdx, size_t endIdx, float shrink) {
    // Margin 12,9,12,12; the title row 22 high with 7 below; tiles 4 apart each side, each a 26 title row over the image.
    float left = 12, top = 9 + 22 + 7;
    for (size_t i = startIdx; i < endIdx; ++i) {
        Tile tile;
        const float tw = std::clamp(desiredWidths[i] * shrink, 100.f, 300.f);
        float x = left + 4;
        tile.box = D2D1::RectF(x, top, x + tw, kHeight - 12);
        tile.close = D2D1::RectF(tile.box.right - 24, top + 1, tile.box.right, top + 25);
        tile.image = D2D1::RectF(x + 4, top + 26 + 4, x + tw - 4, kHeight - 12 - 4);
        if (i < sources.size()) {
            tile.source = sources[i];
            tile.title = Title(sources[i]);
            if (tile.title.empty()) tile.title = name;
        } else {
            FillGroupTile(tile, snapGroups[i - sources.size()]);
        }
        tiles.push_back(std::move(tile));
        left += tw + 8;
    }
}

void WindowPreviews::BuildPreviewPage() {
    closingSent = false;
    closeFade = leaveFade = 1;
    surface.SetPresentation(1, true);
    hoverTile = -1;
    hoverClose = false;
    priorName = drawnName;
    drawnName = name;
    snapGroups = (key == L"#probe") ? std::vector<snap_groups::Group>{} : snap_groups::GroupsFor(sources);
    const size_t totalCount = sources.size() + snapGroups.size();
    HMONITOR screen = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO work{sizeof(work)};
    GetMonitorInfoW(screen, &work);
    surface.UseMonitorDpi(screen);
    const float available = (work.rcWork.right - work.rcWork.left - 24) / surface.Scale() - 24;
    const std::vector<float> desiredWidths = DesiredWidths(work.rcWork);
    {
        int count = int(totalCount);
        int fit = std::max(1, int(std::floor(available / (126 + 8))));
        pageSize = std::clamp(count, 1, fit);
        tileWidth = std::clamp(available / float(pageSize) - 8, 100.f, 300.f);
    }
    pages = std::max(1, int((totalCount + pageSize - 1) / pageSize));
    page = std::clamp(page, 0, pages - 1);
    const size_t startIdx = size_t(page) * pageSize;
    const size_t endIdx = std::min(totalCount, size_t(page + 1) * pageSize);
    float sumDesired = 0.f;
    for (size_t i = startIdx; i < endIdx; ++i) sumDesired += desiredWidths[i] + 8.f;
    const float shrink = (sumDesired > available && sumDesired > 0.f) ? (available / sumDesired) : 1.f;
    PlaceTiles(desiredWidths, startIdx, endIdx, shrink);
}

void WindowPreviews::Rebuild() {
    SendClose();
    sources.erase(std::remove_if(sources.begin(), sources.end(), [](HWND window) { return !IsWindow(window); }), sources.end());
    if (sources.empty()) {
        Disappear();
        return;
    }
    // Reuse existing DWM handles even if this retargets a transition mid-flight.
    FrameClock::Instance().Stop(&morphKey);
    FrameClock::Instance().Stop(&leaveKey);
    FrameClock::Instance().Stop(&closeKey);
    std::vector<Tile> previous = std::move(tiles);
    tiles.clear();
    for (auto& ghost : ghosts) previous.push_back(std::move(ghost));
    ghosts.clear();
    for (auto& tile : previous) tile.alpha = TileAlpha(tile);
    closing = nullptr;
    BuildPreviewPage();
    // Compute exact popup width from the actual per-tile widths in this page.
    float contentSpan = 0.f;
    for (const auto& t : tiles) contentSpan += (t.box.right - t.box.left) + 8.f;
    const float targetWidth = std::max(160.f, 24.f + contentSpan);
    HMONITOR monitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    surface.UseMonitorDpi(monitor);
    float scale = surface.Scale();
    int pw = int(std::lround(targetWidth * scale)), ph = int(std::lround(kHeight * scale));
    RECT placed = DockBeside(anchor, pw, ph, info.rcWork, style::dockEdge, int(std::lround(12 * scale)));
    legibility = readability::At(surface.Handle(), scale);
    StartMorph(std::move(previous), placed, targetWidth);
    outside.Arm(surface.Handle(), kOutsidePress);

}

void WindowPreviews::Release() {
    for (auto& tile : tiles) Unregister(tile);
    for (auto& tile : ghosts) Unregister(tile);
}

// Where the picture goes, cut to the plate, and how much of the source shows for it.
DWM_THUMBNAIL_PROPERTIES WindowPreviews::ThumbnailPlace(const SIZE& srcSize, const D2D1_RECT_F& destDip, float alpha) const {
    const float scale = surface.Scale();
    const float w = destDip.right - destDip.left, h = destDip.bottom - destDip.top;
    const float factor = std::min(w / srcSize.cx, h / srcSize.cy);
    const float fw = factor * srcSize.cx, fh = factor * srcSize.cy;
    DWM_THUMBNAIL_PROPERTIES props{};
    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_OPACITY | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    props.rcDestination = RECT{LONG(std::lround((destDip.left + (w - fw) / 2) * scale)),
                               LONG(std::lround((destDip.top + (h - fh) / 2) * scale)),
                               LONG(std::lround((destDip.left + (w + fw) / 2) * scale)),
                               LONG(std::lround((destDip.top + (h + fh) / 2) * scale))};
    const RECT full = props.rcDestination;
    const RECT plate{0, 0, LONG(std::lround(width * scale)), LONG(std::lround(kHeight * scale))};
    RECT part{};
    const bool inPlate = IntersectRect(&part, &full, &plate) != FALSE;
    props.rcSource = {0, 0, srcSize.cx, srcSize.cy};
    if (inPlate && !EqualRect(&part, &full)) {
        const LONG span = full.right - full.left;
        if (span > 0) {
            props.rcSource.left = MulDiv(part.left - full.left, srcSize.cx, span);
            props.rcSource.right = MulDiv(part.right - full.left, srcSize.cx, span);
            props.rcDestination = part;
        }
    }
    props.opacity = inPlate ? BYTE(255 * std::clamp(alpha * leaveFade * arrival.Head(), 0.f, 1.f)) : 0;
    props.fVisible = props.opacity > 0;
    props.fSourceClientAreaOnly = TRUE;
    return props;
}

void WindowPreviews::PlaceThumbnail(HTHUMBNAIL thumb, SIZE& srcSize, RECT& lastImg, RECT& lastCrop, BYTE& lastOp, bool& pub,
                                    float alpha, const D2D1_RECT_F& destDip) {
    if (!thumb) return;
    if (srcSize.cx <= 0 || srcSize.cy <= 0) {
        if (FAILED(DwmQueryThumbnailSourceSize(thumb, &srcSize)) || srcSize.cx <= 0 || srcSize.cy <= 0) return;
    }
    if (destDip.right - destDip.left <= 1 || destDip.bottom - destDip.top <= 1) return;
    const DWM_THUMBNAIL_PROPERTIES props = ThumbnailPlace(srcSize, destDip, alpha);
    if (pub && props.opacity == lastOp && EqualRect(&lastImg, &props.rcDestination) && EqualRect(&lastCrop, &props.rcSource)) return;
    if (SUCCEEDED(DwmUpdateThumbnailProperties(thumb, &props))) {
        lastImg = props.rcDestination;
        lastCrop = props.rcSource;
        lastOp = props.opacity;
        pub = true;
    }
}

void WindowPreviews::PlaceTileThumbnails(Tile& tile) {
    const float alpha = TileAlpha(tile);
    if (!tile.isGroup) {
        PlaceThumbnail(tile.thumbnail, tile.sourceSize, tile.lastImage, tile.lastCrop, tile.lastOpacity, tile.published, alpha, tile.image);
        return;
    }
    const float iw = tile.image.right - tile.image.left - 6.f;
    const float ih = tile.image.bottom - tile.image.top - 6.f;
    const float ww = std::max(1.f, float(tile.group.workArea.right - tile.group.workArea.left));
    const float wh = std::max(1.f, float(tile.group.workArea.bottom - tile.group.workArea.top));
    const float fit = std::min(iw / ww, ih / wh);
    const float cw = ww * fit, ch = wh * fit;
    const float ox = tile.image.left + 3.f + (iw - cw) / 2.f;
    const float oy = tile.image.top + 3.f + (ih - ch) / 2.f;
    for (auto& pane : tile.panes) {
        const D2D1_RECT_F slot = D2D1::RectF(
            ox + pane.norm.left * cw + 1.5f,
            oy + pane.norm.top * ch + 1.5f,
            ox + pane.norm.right * cw - 1.5f,
            oy + pane.norm.bottom * ch - 1.5f);
        PlaceThumbnail(pane.thumbnail, pane.sourceSize, pane.lastImage, pane.lastCrop, pane.lastOpacity, pane.published, alpha, slot);
    }
}

void WindowPreviews::UpdateThumbnails() {
    for (auto& tile : ghosts) PlaceTileThumbnails(tile);
    for (auto& tile : tiles) PlaceTileThumbnails(tile);
}

void WindowPreviews::DrawPreviewTile(ID2D1DeviceContext*& context, auto& brush) {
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
    auto drawTile = [&](const Tile& tile, bool hot) {
        const float alpha = TileAlpha(tile);
        if (alpha <= .005f) return;
        const D2D1_COLOR_F text = material::Text(alpha);
        if (hot) {
            brush->SetColor(material::Wash(.08f * alpha));
            context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(tile.box.left, tile.box.top + 26, tile.box.right, tile.box.bottom), 10, 10), brush.Get());
        }
        draw::Label(context, tile.title, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(tile.box.left + 5, tile.box.top + 3, tile.box.right - 31, tile.box.top + 23), text,
                    false);
        if (hot && hoverClose) {
            brush->SetColor(material::Wash(.12f * alpha));
            context->FillRoundedRectangle(D2D1::RoundedRect(tile.close, 12, 12), brush.Get());
        }
        glyphs::Draw(context, "close", text, D2D1::Point2F((tile.close.left + tile.close.right) / 2, (tile.close.top + tile.close.bottom) / 2), 12);
        brush->SetColor(D2D1::ColorF(0x38 / 255.f, 0x3D / 255.f, 0x3A / 255.f, alpha));
        context->FillRoundedRectangle(D2D1::RoundedRect(tile.image, kRadius, kRadius), brush.Get());
        if (tile.isGroup) {
            brush->SetColor(material::Wash(.18f * alpha));
            context->DrawRoundedRectangle(D2D1::RoundedRect(tile.image, kRadius, kRadius), brush.Get(), 1.f);
        }
    };
    for (const auto& tile : ghosts) drawTile(tile, false);
    for (size_t i = 0; i < tiles.size(); ++i) drawTile(tiles[i], int(i) == hoverTile);
    context->PopAxisAlignedClip();
}

void WindowPreviews::Render() {
    surface.Draw([&](ID2D1DeviceContext* context) {
        arrival.Content(context, D2D1::RectF(0, 0, width, kHeight), kRadius, [&] {
        context->Clear(D2D1::ColorF(0, 0, 0, 0));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(0x38 / 255.f, 0x3D / 255.f, 0x3A / 255.f), brush.Put());
        if (!brush) return;
        context->PushAxisAlignedClip(D2D1::RectF(0, 0, width, kHeight), D2D1_ANTIALIAS_MODE_ALIASED);
        D2D1_COLOR_F text = material::Text();
        // The heading: the app's name (13), cut before the paging keys.
        const auto heading = D2D1::RectF(15, 9, width - 15 - 80, 9 + 22);
        if (!priorName.empty() && priorName != drawnName && progress < 1) {
            auto oldInk = text;
            oldInk.a *= 1 - progress;
            draw::Label(context, priorName, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, heading, oldInk, false);
        }
        auto headInk = text;
        if (priorName != drawnName) headInk.a *= progress;
        draw::Label(context, drawnName, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, heading, headInk, false);
        DrawPreviewTile(context, brush);
        });
    });
}

int WindowPreviews::HitTile(float x, float y, bool& onClose) const {
    onClose = false;
    for (size_t i = 0; i < tiles.size(); ++i) {
        const Tile& tile = tiles[i];
        if (TileAlpha(tile) < .22f || x < tile.box.left || x >= tile.box.right || y < tile.box.top || y >= tile.box.bottom) continue;
        onClose = x >= tile.close.left && x < tile.close.right && y >= tile.close.top && y < tile.close.bottom;
        return int(i);
    }
    return -1;
}

bool WindowPreviews::TrackPreviewClose(float& x, float& y) {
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

bool WindowPreviews::SwitchPreviewPage(LRESULT& result, float& x, float& y) {
    bool onClose = false;
    int tile = HitTile(x, y, onClose);
    if (tile >= 0) {
        if (tiles[tile].isGroup) {
            const auto group = tiles[tile].group;
            if (onClose) {
                snap_groups::Close(group);
                SetTimer(surface.Handle(), kRebuildTimer, 140, nullptr);
            } else {
                HWND preferred = nullptr;
                for (HWND s : sources) {
                    if (std::any_of(group.members.begin(), group.members.end(), [&](const snap_groups::Member& m) { return m.handle == s; })) {
                        preferred = s;
                        break;
                    }
                }
                snap_groups::Activate(group, preferred);
                Close();
            }
        } else {
            HWND source = tiles[tile].source;
            if (onClose) {
                // CloseSource: the window is asked to close and the popup rebuilt a moment later.
                BeginClose(source);
            } else {
                if (IsWindow(source)) ActivateWindow(source);
                Close();
            }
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

std::optional<bool> WindowPreviews::HandlePreviewEvents(UINT& message, WPARAM& wParam, float& x, float& y) {
    switch (message) {
    case kOutsidePress:
        Disappear();
        return true;
    case WM_TIMER:
        if (wParam == kShowTimer) {
            KillTimer(surface.Handle(), kShowTimer);
            Open();
        } else if (wParam == kHideTimer) {
            KillTimer(surface.Handle(), kHideTimer);
            POINT cursor{};
            if (!overPopup && !(GetCursorPos(&cursor) && PtInRect(&anchor, cursor))) Disappear();
        } else if (wParam == kRefreshTimer) {
            bool gone = std::any_of(sources.begin(), sources.end(), [](HWND window) { return !IsWindow(window); });
            if (gone) Rebuild();
        } else if (wParam == kRebuildTimer) {
            KillTimer(surface.Handle(), kRebuildTimer);
            Rebuild();
        }
        return true;
    case WM_MOUSEMOVE: {
        return TrackPreviewClose(x, y);
    }
    }
    return std::nullopt;
}

bool WindowPreviews::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    if (auto handled = HandlePreviewEvents(message, w, x, y)) return *handled;
    switch (message) {
    case WM_MOUSELEAVE:
        tracking = false;
        overPopup = false;
        hoverTile = -1;
        hoverKey = 0;
        Render();
        Leave();
        return true;
    case WM_LBUTTONUP: {
        return SwitchPreviewPage(result, x, y);
    }
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    default:
        return false;
    }
}

}  // namespace otb
