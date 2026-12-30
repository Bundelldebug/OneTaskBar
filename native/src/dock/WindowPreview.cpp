#include "dock/WindowPreview.h"
#include "gfx/Colours.h"
#include "core/RustFeatures.h"
#include "shell/AdminSupport.h"
#include "ui/GlassMenu.h"
#include "ui/Tip.h"
#include "ui/TouchInput.h"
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
#include "ui/Material.h"
#include "ui/MediaCard.h"
#include "ui/Readability.h"

namespace otb {

namespace {

constexpr UINT kOutsidePress = WM_APP + 121;
constexpr UINT_PTR kShowTimer = 1, kHideTimer = 2, kRefreshTimer = 3, kRebuildTimer = 4, kTitleTimer = 5;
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
    PullEnd(false);
    RestOverTile(false);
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
    overPopup = tracking = false;
    priorName.clear();
    drawnName.clear();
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
    const float targetWidth = toPlate.right;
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

// Where the picture goes, cut to the popup, and how much of the source shows for it. It always fills its place: while a
// tile changes shape the picture is cut, not squeezed.
DWM_THUMBNAIL_PROPERTIES WindowPreviews::ThumbnailPlace(const SIZE& srcSize, const D2D1_RECT_F& destDip, float alpha, bool clientOnly) const {
    const float scale = surface.Scale();
    DWM_THUMBNAIL_PROPERTIES props{};
    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_OPACITY | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    const RECT full{LONG(std::lround(destDip.left * scale)), LONG(std::lround(destDip.top * scale)),
                    LONG(std::lround(destDip.right * scale)), LONG(std::lround(destDip.bottom * scale))};
    const RECT whole{0, LONG(std::lround(plate.top * scale)), LONG(std::lround(plate.right * scale)), LONG(std::lround(plate.bottom * scale))};
    const bool inPlate = IntersectRect(&props.rcDestination, &full, &whole) != FALSE;
    const float factor = std::max(float(full.right - full.left) / srcSize.cx, float(full.bottom - full.top) / srcSize.cy);
    const float left = (srcSize.cx - (full.right - full.left) / factor) / 2;
    const RECT& shown = props.rcDestination;
    props.rcSource = RECT{std::max(0L, LONG(std::lround(left + (shown.left - full.left) / factor))),
                          std::max(0L, LONG(std::lround((shown.top - full.top) / factor))),
                          std::min(srcSize.cx, LONG(std::lround(left + (shown.right - full.left) / factor))),
                          std::min(srcSize.cy, LONG(std::lround((shown.bottom - full.top) / factor)))};
    props.opacity = inPlate ? BYTE(255 * std::clamp(alpha * leaveFade * arrival.Head(), 0.f, 1.f)) : 0;
    props.fVisible = props.opacity > 0;
    props.fSourceClientAreaOnly = clientOnly;
    return props;
}

void WindowPreviews::PlaceThumbnail(HTHUMBNAIL thumb, SIZE& srcSize, RECT& lastImg, RECT& lastCrop, BYTE& lastOp, bool& pub,
                                    float alpha, const D2D1_RECT_F& destDip, bool clientOnly) {
    if (!thumb) return;
    if (srcSize.cx <= 0 || srcSize.cy <= 0) {
        if (FAILED(DwmQueryThumbnailSourceSize(thumb, &srcSize)) || srcSize.cx <= 0 || srcSize.cy <= 0) return;
    }
    if (destDip.right - destDip.left <= 1 || destDip.bottom - destDip.top <= 1) return;
    const DWM_THUMBNAIL_PROPERTIES props = ThumbnailPlace(srcSize, destDip, alpha, clientOnly);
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
        PlaceThumbnail(tile.thumbnail, tile.sourceSize, tile.lastImage, tile.lastCrop, tile.lastOpacity, tile.published, alpha, tile.image, true);
        return;
    }
    // Each window with its frame at its place in the group, a hair apart.
    const float left = tile.image.left, top = tile.image.top, w = tile.image.right - left, h = tile.image.bottom - top;
    const float x = 1.5f / std::max(1.f, w), y = 1.5f / std::max(1.f, h);
    for (auto& pane : tile.panes) {
        const D2D1_RECT_F& at = pane.norm;
        const D2D1_RECT_F slot = D2D1::RectF(left + (at.left > .01f ? at.left + x : 0) * w, top + (at.top > .01f ? at.top + y : 0) * h,
                                             left + (at.right < .99f ? at.right - x : 1) * w, top + (at.bottom < .99f ? at.bottom - y : 1) * h);
        PlaceThumbnail(pane.thumbnail, pane.sourceSize, pane.lastImage, pane.lastCrop, pane.lastOpacity, pane.published, alpha, slot, false);
    }
}

void WindowPreviews::UpdateThumbnails() {
    for (auto& tile : ghosts) PlaceTileThumbnails(tile);
    for (auto& tile : tiles) PlaceTileThumbnails(tile);
}

void WindowPreviews::DrawPageKeys(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush) const {
    const auto key = [&](const D2D1_RECT_F& box, const wchar_t* glyph, bool enabled, bool hot) {
        if (hot && enabled) {
            brush->SetColor(material::Wash(.1f));
            context->FillRoundedRectangle(D2D1::RoundedRect(box, 8, 8), brush);
        }
        draw::Label(context, glyph, 15, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, box, material::Text(enabled ? 1.f : .4f), false);
    };
    key(back, L"‹", page > 0, hoverKey == 2);
    key(next, L"›", page < pages - 1, hoverKey == 3);
}

// The title row over the picture, which DWM lays on the glass.
void WindowPreviews::DrawPreviewTile(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush, const Tile& tile, bool hot) const {
    const float alpha = TileAlpha(tile);
    if (alpha <= .005f || tile.box.right - tile.box.left < 48) return;
    const D2D1_COLOR_F text = material::Text(alpha);
    if (hot) {
        brush->SetColor(material::Wash(.08f * alpha));
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(tile.box.left, tile.box.top + 26, tile.box.right, tile.box.bottom), 10, 10), brush);
    }
    const float inset = TitleInset(tile);
    if (inset > 0) {
        // A dot for the window in use, the bar of the window button for a minimized one.
        const bool low = IsIconic(tile.source);
        const float middle = tile.box.top + 13, from = tile.box.left + 6;
        brush->SetColor(low ? material::Text(.6f * alpha) : D2D1::ColorF(style::Dark() ? colour::kMarkBlue : colour::kBlue, alpha));
        context->FillRoundedRectangle(D2D1::RoundedRect(low ? D2D1::RectF(from, middle + 2, from + 9, middle + 4) : D2D1::RectF(from, middle - 3, from + 6, middle + 3), low ? 1.f : 3.f, low ? 1.f : 3.f), brush);
    }
    draw::Label(context, tile.title, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(tile.box.left + 5 + inset, tile.box.top + 3, tile.box.right - 31, tile.box.top + 23), text, false);
    if (hot && hoverClose) {
        brush->SetColor(material::Wash(.12f * alpha));
        context->FillRoundedRectangle(D2D1::RoundedRect(tile.close, 12, 12), brush);
    }
    glyphs::Draw(context, "close", text, D2D1::Point2F((tile.close.left + tile.close.right) / 2, (tile.close.top + tile.close.bottom) / 2), 12);
    // Under the picture until DWM has one.
    brush->SetColor(D2D1::ColorF(colour::kPreviewFace, alpha));
    context->FillRoundedRectangle(D2D1::RoundedRect(tile.image, kRadius, kRadius), brush);
}

// The app's name, cut before the paging keys.
void WindowPreviews::DrawHeading(ID2D1DeviceContext* context) const {
    const auto line = D2D1::RectF(15, plate.top + 9, width - 15 - (pages > 1 ? 80 : 0), plate.top + 31);
    auto ink = material::Text();
    if (!priorName.empty() && priorName != drawnName && progress < 1) {
        auto old = ink;
        old.a *= 1 - progress;
        draw::Label(context, priorName, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, line, old, false);
    }
    if (priorName != drawnName) ink.a *= progress;
    draw::Label(context, drawnName, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, line, ink, false);
}

void WindowPreviews::Render() {
    surface.Draw([&](ID2D1DeviceContext* context) {
        arrival.Content(context, plate, kRadius, [&] {
            context->Clear(D2D1::ColorF(colour::kBlack, 0));
            Com<ID2D1SolidColorBrush> brush;
            context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite), brush.Put());
            if (!brush) return;
            context->PushAxisAlignedClip(plate, D2D1_ANTIALIAS_MODE_ALIASED);
            DrawHeading(context);
            if (pages > 1) DrawPageKeys(context, brush.Get());
            if (player) DrawPlayerKeys(context, brush.Get());
            for (const auto& tile : ghosts) DrawPreviewTile(context, brush.Get(), tile, false);
            for (size_t i = 0; i < tiles.size(); ++i) DrawPreviewTile(context, brush.Get(), tiles[i], int(i) == hoverTile);
            context->PopAxisAlignedClip();
        });
    });
}

void WindowPreviews::ReadPlayer() {
    if (!session) session.reset(new MediaSession(surface.Handle()));
    media = session->Read();
    player = media.active && (probePlayer || MediaCard::Plays(sources, media.appId));
}

// The player went on, stopped or closed while its windows show.
void WindowPreviews::PlayerChanged() {
    if (!surface.Visible() || closing || !session) return;
    const auto now = session->Read();
    if (now.version == media.version) return;
    if ((now.active && (probePlayer || MediaCard::Plays(sources, now.appId))) != player) {
        Rebuild();
        return;
    }
    media = now;
    if (player) Render();
}

D2D1_RECT_F WindowPreviews::PlayerKey(int which) const {
    const float x = width / 2 + float(which - 1) * 44, y = plate.bottom - 25;
    return D2D1::RectF(x - 16, y - 16, x + 16, y + 16);
}

bool WindowPreviews::PlayerCan(int which) const { return which == 0 ? media.canPrevious : which == 2 ? media.canNext : media.canPlay; }

void WindowPreviews::DrawPlayerKeys(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush) const {
    const char* marks[] = {"previous", media.playing ? "pause" : "play", "next"};
    for (int i = 0; i < 3; ++i) {
        const auto box = PlayerKey(i);
        const bool can = PlayerCan(i);
        if (can && hoverKey == 4 + i) {
            brush->SetColor(material::Wash(.1f));
            context->FillRoundedRectangle(D2D1::RoundedRect(box, 16, 16), brush);
        }
        glyphs::Draw(context, marks[i], material::Text(can ? 1.f : .35f), D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2), i == 1 ? 18.f : 16.f);
    }
}

void WindowPreviews::PressPlayerKey(int which) {
    if (!session || !PlayerCan(which)) return;
    if (which == 0) session->Previous();
    else if (which == 1) session->PlayPause();
    else session->Next();
}

namespace {
constexpr int kPullEscape = 0x6177;
}

void WindowPreviews::PullStart(float x, float y) {
    bool onClose = false;
    const int tile = HitTile(x, y, onClose);
    pulling = false;
    pulled = tile >= 0 && !onClose && !tiles[size_t(tile)].isGroup && pull ? tiles[size_t(tile)].source : nullptr;
    if (!pulled) return;
    input::PointerPosition(&pulledFrom);
    SetCapture(surface.Handle());
}

bool WindowPreviews::PullMove() {
    if (!pulled || GetCapture() != surface.Handle()) return false;
    POINT at{};
    input::PointerPosition(&at);
    if (!pulling) {
        const float reach = surface.Scale();
        if (std::abs(at.x - pulledFrom.x) < GetSystemMetrics(SM_CXDRAG) * 2 * reach && std::abs(at.y - pulledFrom.y) < GetSystemMetrics(SM_CYDRAG) * 2 * reach) return true;
        pulling = true;
        RestOverTile(false);
        RegisterHotKey(surface.Handle(), kPullEscape, MOD_NOREPEAT, VK_ESCAPE);
    }
    overPopup = true;
    KillTimer(surface.Handle(), kHideTimer);
    // Back over the popup it is not taken anywhere.
    RECT own{};
    GetWindowRect(surface.Handle(), &own);
    pull(pulled, at, PtInRect(&own, at) ? Pull::Cancel : Pull::Move);
    return true;
}

// True when a pull has ended, whether or not anything was moved: the press is no click then.
bool WindowPreviews::PullEnd(bool drop) {
    const HWND window = std::exchange(pulled, nullptr);
    if (!window) return false;
    const bool moved = std::exchange(pulling, false);
    if (GetCapture() == surface.Handle()) ReleaseCapture();
    if (!moved) return false;
    UnregisterHotKey(surface.Handle(), kPullEscape);
    POINT at{};
    input::PointerPosition(&at);
    RECT own{};
    GetWindowRect(surface.Handle(), &own);
    const bool away = drop && IsWindow(window) && !PtInRect(&own, at);
    pull(window, at, away ? Pull::Drop : Pull::Cancel);
    if (away) Close();
    return true;
}

float WindowPreviews::TitleInset(const Tile& tile) {
    return tile.isGroup ? 0.f : IsIconic(tile.source) ? 13.f : tile.source == GetForegroundWindow() ? 10.f : 0.f;
}

void WindowPreviews::RestOverTile(bool hot) {
    ui::HideTip(surface.Handle());
    KillTimer(surface.Handle(), kTitleTimer);
    if (hot) SetTimer(surface.Handle(), kTitleTimer, 600, nullptr);
}

// The previews go first: their live pictures would lie over the menu.
void WindowPreviews::TileMenu(HWND source) {
    enum { kSize = 1, kMinimize, kTop, kOthers, kClose, kLeftHalf, kRightHalf, kMini, kSizes = 20, kSeeThrough = 100 };
    std::vector<HWND> others;
    for (HWND window : sources)
        if (window != source && IsWindow(window)) others.push_back(window);
    Close();
    if (!IsWindow(source)) return;
    const LONG_PTR look = GetWindowLongPtrW(source, GWL_STYLE);
    const bool large = IsZoomed(source), low = IsIconic(source), top = otb_window_topmost(source);
    std::vector<GlassMenuItem> entries;
    if (low || (look & WS_MAXIMIZEBOX)) entries.push_back({kSize, low || large ? L"이전 크기로" : L"최대화", "window"});
    if (!low && (look & WS_MINIMIZEBOX)) entries.push_back({kMinimize, L"최소화", "show-desktop"});
    if (look & WS_THICKFRAME) {
        entries.push_back({kLeftHalf, L"왼쪽 절반에 놓기", "back"});
        entries.push_back({kRightHalf, L"오른쪽 절반에 놓기", "chevron"});
    }
    entries.push_back({kTop, top ? L"항상 위에 표시 해제" : L"항상 위에 표시", "pin"});
    entries.push_back({kMini, L"작은 화면으로 띄우기", "second-screen"});
    if (!low) entries.push_back(SeeThroughMenu(source, kSeeThrough));
    entries.push_back(SizeMenu(source, kSizes));
    entries.push_back({});
    if (!others.empty()) entries.push_back({kOthers, L"다른 창 모두 닫기", "close"});
    entries.push_back({kClose, L"창 닫기", "close"});
    POINT at;
    input::PointerPosition(&at);
    const int choice = glass_menu::Run(entries, at);
    if (choice == kOthers) {
        for (HWND window : others)
            if (IsWindow(window)) admin::Close(window);
    }
    if (!IsWindow(source)) return;
    if (choice == kSize) {
        ShowWindowAsync(source, low || large ? SW_RESTORE : SW_MAXIMIZE);
        ActivateWindow(source);
    } else if (choice == kLeftHalf || choice == kRightHalf) {
        otb_window_tile(source, source, 2, choice == kRightHalf);
        ActivateWindow(source);
    } else if (choice == kMinimize) {
        if (!admin::Minimize(source)) ShowWindowAsync(source, SW_MINIMIZE);
    } else if (choice == kMini) {
        otb_mini_show(source);
    } else if (choice >= kSizes && choice < kSizes + 7) {
        otb_window_size(source, choice - kSizes);
        ActivateWindow(source);
    } else if (choice > kSeeThrough) {
        otb_window_set_opacity(source, choice - kSeeThrough);
    } else if (choice == kTop) {
        otb_window_set_topmost(source, !top, nullptr);
    } else if (choice == kClose) {
        admin::Close(source);
    }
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
    for (int i = 0; player && !keyHot && i < 3; ++i) {
        const auto box = PlayerKey(i);
        if (x >= box.left && x < box.right && y >= box.top && y < box.bottom) keyHot = 4 + i;
    }
    if (tile != hoverTile || onClose != hoverClose || keyHot != hoverKey) {
        RestOverTile(tile >= 0 && !onClose);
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
    } else if (player) {
        for (int i = 0; i < 3; ++i) {
            const auto box = PlayerKey(i);
            if (x >= box.left && x < box.right && y >= box.top && y < box.bottom) PressPlayerKey(i);
        }
    }
    result = 0;
    return true;
}

std::optional<bool> WindowPreviews::HandlePreviewEvents(UINT& message, WPARAM& wParam, float& x, float& y) {
    switch (message) {
    case kOutsidePress:
        Disappear();
        return true;
    case MediaSession::kMediaMessage:
        PlayerChanged();
        return true;
    case WM_TIMER:
        if (wParam == kShowTimer) {
            KillTimer(surface.Handle(), kShowTimer);
            Open();
        } else if (wParam == kHideTimer) {
            KillTimer(surface.Handle(), kHideTimer);
            POINT cursor{};
            if (!heldOpen && !overPopup && !(GetCursorPos(&cursor) && PtInRect(&anchor, cursor))) Disappear();
        } else if (wParam == kRefreshTimer) {
            bool gone = std::any_of(sources.begin(), sources.end(), [](HWND window) { return !IsWindow(window); });
            if (gone || (progress >= 1 && !closing && ShapesChanged())) Rebuild();
        } else if (wParam == kRebuildTimer) {
            KillTimer(surface.Handle(), kRebuildTimer);
            Rebuild();
        } else if (wParam == kTitleTimer) {
            KillTimer(surface.Handle(), kTitleTimer);
            if (!overPopup || hoverClose || hoverTile < 0 || hoverTile >= int(tiles.size())) return true;
            const Tile& tile = tiles[size_t(hoverTile)];
            const float room = tile.box.right - 31 - tile.box.left - 5 - TitleInset(tile);
            if (draw::TextWidth(tile.title, 11, DWRITE_FONT_WEIGHT_NORMAL) > room) ui::ShowTip(surface.Handle(), tile.title);
        }
        return true;
    case WM_MOUSEMOVE: {
        if (PullMove()) return true;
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
        RestOverTile(false);
        hoverTile = -1;
        hoverKey = 0;
        Render();
        Leave();
        return true;
    case WM_LBUTTONDOWN:
        PullStart(x, y);
        return true;
    case WM_CAPTURECHANGED:
        PullEnd(false);
        return true;
    case WM_HOTKEY:
        PullEnd(false);
        return true;
    case WM_LBUTTONUP: {
        if (PullEnd(true)) return true;
        return SwitchPreviewPage(result, x, y);
    }
    case WM_MBUTTONUP:
    case WM_RBUTTONUP: {
        bool onClose = false;
        const int tile = HitTile(x, y, onClose);
        result = 0;
        if (tile < 0 || tiles[size_t(tile)].isGroup) return true;
        if (message == WM_MBUTTONUP) BeginClose(tiles[size_t(tile)].source);
        else TileMenu(tiles[size_t(tile)].source);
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
