// The previews' sizes and places: every window's tile is as wide and as tall as its own picture, side by side.
#include "dock/WindowPreview.h"

#include <algorithm>
#include <cmath>

#include "ui/Loc.h"
#include "ui/Style.h"

namespace otb {
namespace {
constexpr float kMaxWidth = 300, kMaxHeight = 230, kMinWidth = 100, kMinHeight = 64;

std::wstring Title(HWND window) {
    wchar_t text[512] = L"";
    GetWindowTextW(window, text, 512);
    return text;
}

float Width(const D2D1_RECT_F& box) { return box.right - box.left; }

bool Same(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
    return std::abs(a.left - b.left) < 1 && std::abs(a.right - b.right) < 1 && std::abs(a.top - b.top) < 1 && std::abs(a.bottom - b.bottom) < 1;
}

// A tile that is not there yet, or no longer: nothing wide, where it comes from or goes to.
D2D1_RECT_F Closed(float x, const D2D1_RECT_F& like) { return D2D1::RectF(x, like.top, x, like.bottom); }
}  // namespace

// What DWM shows of the window without its frame. It knows a minimised window's last picture too.
SIZE WindowPreviews::ClientPicture(HWND window) const {
    SIZE size{};
    HTHUMBNAIL picture = nullptr;
    if (SUCCEEDED(DwmRegisterThumbnail(surface.Handle(), window, &picture))) {
        DWM_THUMBNAIL_PROPERTIES props{};
        props.dwFlags = DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
        props.fSourceClientAreaOnly = TRUE;
        if (FAILED(DwmUpdateThumbnailProperties(picture, &props)) || FAILED(DwmQueryThumbnailSourceSize(picture, &size))) size = {};
        DwmUnregisterThumbnail(picture);
    }
    if (size.cx > 0 && size.cy > 0) return size;
    RECT box{};
    WINDOWPLACEMENT place{sizeof(place)};
    if (IsIconic(window) && GetWindowPlacement(window, &place)) box = place.rcNormalPosition;
    else GetWindowRect(window, &box);
    return SIZE{std::max<LONG>(1, box.right - box.left), std::max<LONG>(1, box.bottom - box.top)};
}

// The window's own shape; one much smaller than the screen gets a smaller picture.
D2D1_SIZE_F WindowPreviews::PictureSize(SIZE source, const RECT& work, float scale) {
    float w = float(std::max<LONG>(1, source.cx)), h = float(std::max<LONG>(1, source.cy));
    const float share = std::max(w / float(std::max<LONG>(1, work.right - work.left)), h / float(std::max<LONG>(1, work.bottom - work.top)));
    const float fit = std::min({kMaxWidth / w * std::clamp(share * 2, .62f, 1.f), kMaxHeight / h * std::clamp(share * 2, .62f, 1.f), 1 / scale});
    w *= fit;
    h *= fit;
    const float grow = std::min({std::max({1.f, kMinWidth / w, kMinHeight / h}), kMaxWidth / w, kMaxHeight / h});
    // Only a window far narrower or flatter than a tile can be is cut at its edges.
    return D2D1::SizeF(std::max(w * std::max(1.f, grow), kMinWidth), std::max(h * std::max(1.f, grow), kMinHeight));
}

// Too many for the screen's width: all of them smaller, none below the narrowest tile.
void WindowPreviews::ShrinkToFit(std::vector<D2D1_SIZE_F>& sizes, float available) {
    for (int turn = 0; turn < 8; ++turn) {
        float fixed = -kGap, loose = 0;
        for (const auto& size : sizes) {
            fixed += 2 * kFrame + kGap;
            (size.width > kMinWidth ? loose : fixed) += size.width;
        }
        if (fixed + loose <= available + .5f || loose <= 0) return;
        const float by = std::max(.1f, (available - fixed) / loose);
        for (auto& size : sizes) {
            if (size.width <= kMinWidth) continue;
            size.height = std::max(kMinHeight, size.height * std::max(by, kMinWidth / size.width));
            size.width = std::max(kMinWidth, size.width * by);
        }
    }
}

void WindowPreviews::FillGroupTile(Tile& tile, const snap_groups::Group& grp) {
    tile.isGroup = true;
    tile.group = grp;
    std::wstring joined;
    for (const auto& m : grp.members) {
        std::wstring t = Title(m.handle);
        if (t.empty()) t = m.title;
        if (t.size() > 18) t = t.substr(0, 17) + L"…";
        if (!t.empty()) joined += (joined.empty() ? L"" : L" + ") + t;
    }
    const std::wstring label = loc::T(L"그룹");
    tile.title = joined.empty() ? label : (label + L" · " + joined);
    const float ww = std::max(1.f, float(grp.workArea.right - grp.workArea.left));
    const float wh = std::max(1.f, float(grp.workArea.bottom - grp.workArea.top));
    for (const auto& m : grp.members) {
        GroupPane p;
        p.source = m.handle;
        p.norm = D2D1::RectF(std::clamp(float(m.rect.left - grp.workArea.left) / ww, 0.f, 1.f),
                             std::clamp(float(m.rect.top - grp.workArea.top) / wh, 0.f, 1.f),
                             std::clamp(float(m.rect.right - grp.workArea.left) / ww, 0.f, 1.f),
                             std::clamp(float(m.rect.bottom - grp.workArea.top) / wh, 0.f, 1.f));
        tile.panes.push_back(p);
    }
}

// The plate is as high as its tallest tile and stands on the dock's side of the window.
D2D1_RECT_F WindowPreviews::PlateFor(float plateWidth, float tallest) const {
    const float height = kHead + tallest + kFoot + (player ? kPlayer : 0), room = kHeight - height;
    const float top = style::dockEdge == 1 ? 0.f : style::dockEdge == 0 || style::dockEdge == 2 ? room / 2 : room;
    return D2D1::RectF(0, top, plateWidth, top + height);
}

void WindowPreviews::PlaceTiles(const std::vector<D2D1_SIZE_F>& sizes, const std::vector<SIZE>& pictures, size_t first) {
    float span = 2 * kSide - kGap, tallest = 0;
    for (const auto& size : sizes) {
        span += size.width + 2 * kFrame + kGap;
        tallest = std::max(tallest, size.height + kTitle + kFrame);
    }
    toPlate = PlateFor(std::max(160.f, span), tallest);
    float left = kSide + (toPlate.right - span) / 2;
    const float top = toPlate.top + kHead;
    for (size_t k = 0; k < sizes.size(); ++k) {
        const size_t i = first + k;
        Tile tile;
        tile.box = D2D1::RectF(left, top, left + sizes[k].width + 2 * kFrame, top + sizes[k].height + kTitle + kFrame);
        tile.sourceSize = pictures[k];
        if (i < sources.size()) {
            tile.source = sources[i];
            tile.title = Title(sources[i]);
            if (tile.title.empty()) tile.title = name;
        } else {
            FillGroupTile(tile, snapGroups[i - sources.size()]);
        }
        left = tile.box.right + kGap;
        tiles.push_back(std::move(tile));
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
    ReadPlayer();
    snapGroups = key == L"#probe" ? std::vector<snap_groups::Group>{} : snap_groups::GroupsFor(sources);
    HMONITOR screen = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO work{sizeof(work)};
    GetMonitorInfoW(screen, &work);
    surface.UseMonitorDpi(screen);
    const size_t total = sources.size() + snapGroups.size();
    const float available = (work.rcWork.right - work.rcWork.left - 24) / surface.Scale() - 2 * kSide;
    const size_t fitting = size_t(std::max(1.f, std::floor((available + kGap) / (kMinWidth + 2 * kFrame + kGap))));
    pageSize = int(std::clamp<size_t>(total, 1, fitting));
    pages = int((total + pageSize - 1) / pageSize);
    page = std::clamp(page, 0, pages - 1);
    std::vector<D2D1_SIZE_F> sizes;
    std::vector<SIZE> pictures;
    const size_t first = size_t(page) * pageSize;
    for (size_t i = first; i < std::min(total, first + pageSize); ++i) {
        const RECT* group = i < sources.size() ? nullptr : &snapGroups[i - sources.size()].workArea;
        pictures.push_back(group ? SIZE{group->right - group->left, group->bottom - group->top} : ClientPicture(sources[i]));
        sizes.push_back(PictureSize(pictures.back(), work.rcWork, surface.Scale()));
    }
    ShrinkToFit(sizes, available);
    PlaceTiles(sizes, pictures, first);
}

// A window resized while its preview shows gets a tile of the new shape.
bool WindowPreviews::ShapesChanged() const {
    return std::any_of(tiles.begin(), tiles.end(), [this](const Tile& tile) {
        if (tile.isGroup || !IsWindow(tile.source)) return false;
        const SIZE now = ClientPicture(tile.source);
        return now.cx != tile.sourceSize.cx || now.cy != tile.sourceSize.cy;
    });
}

bool WindowPreviews::SameWindows(const Tile& a, const Tile& b) {
    if (a.isGroup != b.isGroup || a.panes.size() != b.panes.size()) return false;
    if (!a.isGroup) return a.source == b.source;
    return std::equal(a.panes.begin(), a.panes.end(), b.panes.begin(), [](const GroupPane& x, const GroupPane& y) { return x.source == y.source; });
}

// Keeps the actual pictures of windows shown before. A quick A -> B -> A finds A even among the fading tiles.
bool WindowPreviews::TakePictures(Tile& tile, std::vector<Tile>& previous) {
    auto old = std::find_if(previous.begin(), previous.end(), [&](const Tile& other) { return SameWindows(tile, other); });
    if (old == previous.end()) return false;
    tile.from = old->box;
    tile.fromAlpha = old->alpha;
    std::swap(tile.thumbnail, old->thumbnail);
    for (size_t k = 0; k < tile.panes.size(); ++k) {
        std::swap(tile.panes[k].thumbnail, old->panes[k].thumbnail);
        tile.panes[k].sourceSize = old->panes[k].sourceSize;
    }
    previous.erase(old);
    return true;
}

// Another app's windows: the tiles that are there take the new shapes in order, and further ones open or close at the end.
void WindowPreviews::PairTiles(std::vector<Tile>& previous) {
    std::vector<D2D1_RECT_F> slots;
    for (const auto& old : previous)
        if (Width(old.box) > 4 && std::none_of(slots.begin(), slots.end(), [&](const auto& slot) { return Same(slot, old.box); })) slots.push_back(old.box);
    std::sort(slots.begin(), slots.end(), [](const auto& a, const auto& b) { return a.left < b.left; });
    for (size_t i = 0; i < tiles.size(); ++i)
        tiles[i].from = i < slots.size() ? slots[i] : Closed(slots.empty() ? tiles[i].box.left : slots.back().right, tiles[i].box);
    for (auto& old : previous) {
        const size_t at = size_t(std::find_if(slots.begin(), slots.end(), [&](const auto& slot) { return Same(slot, old.box); }) - slots.begin());
        old.to = at < tiles.size() ? tiles[at].box : Closed(tiles.back().box.right, old.box);
    }
}

// Some windows stay: their tiles move, a new one opens beside its neighbour and a gone one closes there.
void WindowPreviews::PairAround(std::vector<Tile>& previous, const std::vector<bool>& kept) {
    const size_t firstKept = size_t(std::find(kept.begin(), kept.end(), true) - kept.begin());
    for (size_t i = 0; i < tiles.size(); ++i)
        if (!kept[i]) tiles[i].from = Closed(i ? tiles[i - 1].from.right : tiles[firstKept].from.left, tiles[i].box);
    for (auto& old : previous) {
        old.to = Closed(tiles[firstKept].box.left, old.box);
        for (size_t i = 0; i < tiles.size(); ++i) {
            if (!kept[i]) continue;
            if (Same(tiles[i].from, old.box)) {
                old.to = tiles[i].box;
                break;
            }
            if (tiles[i].from.right <= old.box.left + 1) old.to = Closed(tiles[i].box.right, old.box);
        }
    }
}

void WindowPreviews::MatchTiles(std::vector<Tile> previous, bool animate) {
    std::vector<bool> kept;
    for (auto& tile : tiles) {
        tile.to = tile.from = tile.box;
        tile.fromAlpha = 0;
        kept.push_back(TakePictures(tile, previous));
        if (!kept.back()) Bind(tile);
    }
    if (animate) {
        if (std::find(kept.begin(), kept.end(), true) != kept.end()) PairAround(previous, kept);
        else PairTiles(previous);
    }
    for (auto& old : previous) {
        if (!animate || old.alpha <= .02f || ghosts.size() >= size_t(2 * pageSize + 4)) {
            Unregister(old);
            continue;
        }
        old.from = old.box;
        old.fromAlpha = old.alpha;
        ghosts.push_back(std::move(old));
    }
}

}  // namespace otb
