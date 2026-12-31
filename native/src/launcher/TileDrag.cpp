#include "launcher/TileDrag.h"
#include "ui/Material.h"

#include <algorithm>
#include <cmath>

#include "core/Com.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"

namespace otb {

namespace {
// The middle of a tile takes another app into a folder: these parts of its width and height.
constexpr float kGroupLeft = .30f, kGroupRight = .70f, kGroupTop = 10, kGroupBottom = .66f;
// Held this near the top or bottom (DIPs) for so long (seconds), the page turns.
constexpr float kPageEdge = 28;
constexpr double kPageDwell = .45;
bool SameKey(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }
bool Inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
}  // namespace

TileDrag::TileDrag() = default;

TileDrag::~TileDrag() {
    FrameClock::Instance().Stop(this);
}

void TileDrag::Bind(HWND window, Host bound) {
    owner = window;
    host = std::move(bound);
}

void TileDrag::Begin(const wchar_t* shownFile, const std::wstring& openFolder, const D2D1_RECT_F& viewport, const D2D1_RECT_F& heading) {
    file = shownFile;
    folder = openFolder;
    view = viewport;
    title = heading;
    places.clear();
}

void TileDrag::Slot(const std::wstring& key, bool isFolder, const D2D1_RECT_F& rect) {
    places.push_back(Place{key, isFolder, rect});
}

int TileDrag::Find(const std::wstring& key) const {
    for (size_t i = 0; i < places.size(); ++i)
        if (SameKey(places[i].key, key)) return int(i);
    return -1;
}

void TileDrag::Draw(ID2D1DeviceContext* context, const std::wstring& key, const std::function<void()>& body) {
    int at = Find(key);
    if (at < 0) {
        body();
        return;
    }
    const D2D1_RECT_F rect = places[at].rect;
    auto pending = from.find(key);
    if (pending != from.end()) {
        Move& move = moves[key];
        move.x.value = pending->second.x - rect.left;
        move.y.value = pending->second.y - rect.top;
        move.x.Start(0, timing.slide, 1);
        move.y.Start(0, timing.slide, 1);
        from.erase(pending);
        Animate();
    }
    float x = 0, y = 0;
    auto move = moves.find(key);
    if (move != moves.end()) {
        x = move->second.x.value;
        y = move->second.y.value;
    }
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Translation(x, y) * before);
    // The folder it would join (#38FFFFFF, the button's 18 corners).
    if (!group.empty() && SameKey(group, key)) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(material::Wash(0x38 / 255.f), brush.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, 18, 18), brush.Get());
    }
    bool held = dragging && SameKey(source, key);
    if (held)
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .28f),
                           nullptr);
    body();
    if (held) context->PopLayer();
    context->SetTransform(before);
}

int TileDrag::At(float x, float y) const {
    if (!Inside(view, x, y)) return -1;
    for (size_t i = 0; i < places.size(); ++i)
        if (Inside(places[i].rect, x, y)) return int(i);
    return -1;
}

// CanGroup: an app over the middle of another tile, in the top level only.
bool TileDrag::Groups(int target, float x, float y) const {
    if (!folder.empty() || sourceFolder || SameKey(places[target].key, source)) return false;
    const D2D1_RECT_F& r = places[target].rect;
    float width = r.right - r.left, height = r.bottom - r.top, lx = x - r.left, ly = y - r.top;
    return lx > width * kGroupLeft && lx < width * kGroupRight && ly > kGroupTop && ly < height * kGroupBottom;
}

bool TileDrag::Pointer(UINT message, float x, float y) {
    if (message == WM_LBUTTONDOWN) {
        armed.clear();
        int at = At(x, y);
        if (at >= 0 && !dragging) {
            armed = places[at].key;
            origin = D2D1::Point2F(x, y);
        }
        return false;
    }
    if (message == WM_MOUSEMOVE) {
        if (dragging) {
            last = D2D1::Point2F(x, y);
            Follow();
            Preview(x, y);
            return true;
        }
        if (armed.empty()) return false;
        if (!input::LeftPressed()) {
            armed.clear();
            return false;
        }
        if (std::abs(x - origin.x) < 4 && std::abs(y - origin.y) < 4) return false;
        if (!data::Writable() || Find(armed) < 0) {
            armed.clear();
            return false;
        }
        Start(x, y);
        return true;
    }
    if (message == WM_LBUTTONUP) {
        armed.clear();
        if (!dragging) return false;
        Drop(x, y);
        return true;
    }
    return false;
}

void TileDrag::Start(float x, float y) {
    source = armed;
    armed.clear();
    dragging = true;
    previewed = false;
    timing = DragTiming::Read();
    group.clear();
    pendingGroup.clear();
    pendingReorderKey.clear();
    pendingReorderAfter = false;
    from.clear();
    moves.clear();
    edge = groupHold = reorderHold = 0;
    last = D2D1::Point2F(x, y);
    const int idx = Find(source);
    if (idx < 0 || idx >= int(places.size())) {
        dragging = false;
        return;
    }
    sourceFolder = places[idx].folder;
    const D2D1_RECT_F rect = places[idx].rect;
    size = D2D1::SizeF(rect.right - rect.left, rect.bottom - rect.top);
    host.resetPresses();
    if (GetCapture() != owner) SetCapture(owner);
    if (!ghost) ghost.reset(new Surface(L"One TaskBar · drag", true));
    POINT at;
    input::PointerPosition(&at);
    ghost->UseMonitorDpi(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST));
    float scale = ghost->Scale();
    int width = int(std::ceil(size.width * scale)), height = int(std::ceil(size.height * scale));
    ghost->Place(at.x - width / 2, at.y - height / 2, width, height);
    std::wstring key = source;
    ghost->Draw([&](ID2D1DeviceContext* context) {
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .94f),
                           nullptr);
        host.draw(context, key, D2D1::RectF(0, 0, size.width, size.height));
        context->PopLayer();
    });
    ghost->Show();
    edge = 0;
    Animate();
    host.render();
}

void TileDrag::Follow() {
    // The probe drags without a ghost; a real pointer over the panel then still reports moves.
    if (!ghost) return;
    POINT at;
    input::PointerPosition(&at);
    int width = ghost->PixelWidth(), height = ghost->PixelHeight();
    ghost->Place(at.x - width / 2, at.y - height / 2, width, height);
}

void TileDrag::Slide(const std::wstring& key, float x, float y) {
    auto found = moves.find(key);
    if (found == moves.end()) {
        if (x == 0 && y == 0) return;
        Move still;
        still.x.value = still.x.to = still.y.value = still.y.to = 0;
        found = moves.emplace(key, still).first;
    }
    if (found->second.x.to != x) found->second.x.Start(x, timing.slide, 1);
    if (found->second.y.to != y) found->second.y.Start(y, timing.slide, 1);
}

void TileDrag::ApplyReorder(int target, bool after, int moving) {
    previewed = true;
    if (moving >= 0) {
        std::vector<int> order;
        for (int i = 0; i < int(places.size()); ++i)
            if (i != moving) order.push_back(i);
        auto anchor = std::find(order.begin(), order.end(), target);
        if (anchor == order.end()) return;
        order.insert(anchor + (after ? 1 : 0), moving);
        for (int slot = 0; slot < int(order.size()); ++slot) {
            const Place& place = places[order[slot]];
            Slide(place.key, places[slot].rect.left - place.rect.left, places[slot].rect.top - place.rect.top);
        }
    } else {
        // Cross-page drag: source lives on another page, so shift slots at and after the drop point forward.
        int insertAt = target + (after ? 1 : 0);
        for (int i = 0; i < int(places.size()); ++i) {
            if (i < insertAt) {
                Slide(places[i].key, 0, 0);
            } else if (i + 1 < int(places.size())) {
                Slide(places[i].key, places[i + 1].rect.left - places[i].rect.left, places[i + 1].rect.top - places[i].rect.top);
            } else {
                const float dx = places.size() >= 2 ? (places[1].rect.left - places[0].rect.left) : size.width;
                Slide(places[i].key, dx * .35f, 0);
            }
        }
    }
}

void TileDrag::Preview(float x, float y, bool immediate) {
    std::wstring before = group;
    // Over the folder heading: nothing moves (the drop takes the app out).
    int target = At(x, y);
    int moving = Find(source);
    if (target < 0 || SameKey(places[target].key, source)) {
        group.clear();
        pendingGroup.clear();
        pendingReorderKey.clear();
        groupHold = reorderHold = 0;
        for (const auto& place : places) Slide(place.key, 0, 0);
    } else if (Groups(target, x, y)) {
        pendingReorderKey.clear();
        reorderHold = 0;
        const std::wstring& key = places[target].key;
        if (immediate || timing.folder <= 0. || SameKey(group, key)) {
            group = key;
            pendingGroup.clear();
            groupHold = 0;
            previewed = true;
            for (const auto& place : places) Slide(place.key, 0, 0);
        } else {
            // Hold briefly over the tile center before activating folder merge; keep tiles calm so the target doesn't dodge.
            group.clear();
            if (!SameKey(pendingGroup, key)) {
                pendingGroup = key;
                groupHold = 0;
            }
        }
    } else {
        group.clear();
        pendingGroup.clear();
        groupHold = 0;
        const D2D1_RECT_F& r = places[target].rect;
        const bool after = x - r.left >= (r.right - r.left) / 2;
        if (immediate || timing.reorder <= 0.) {
            pendingReorderKey.clear();
            reorderHold = 0;
            ApplyReorder(target, after, moving);
        } else if (!SameKey(pendingReorderKey, places[target].key) || pendingReorderAfter != after) {
            pendingReorderKey = places[target].key;
            pendingReorderAfter = after;
            reorderHold = 0;
        }
    }
    Animate();
    if (before != group) host.render();
}

void TileDrag::Refresh() {
    if (!dragging) return;
    moves.clear();
    group.clear();
    pendingGroup.clear();
    pendingReorderKey.clear();
    groupHold = reorderHold = 0;
    Preview(last.x, last.y);
}

void TileDrag::Drop(float x, float y) {
    POINT at{};
    input::PointerPosition(&at);
    if (host.pin && host.pin(source, at)) {
        Finish();
        host.render();
        return;
    }
    bool changed = false, closeFolder = false;
    int target = At(x, y);
    if (!folder.empty() && Inside(title, x, y)) {
        changed = closeFolder = data::ExtractFromFolder(file, source);
    } else if (target >= 0 && !SameKey(places[target].key, source)) {
        // WYSIWYG: merge into a folder only after the folder highlight actually appeared.
        if (!group.empty() && SameKey(group, places[target].key)) {
            changed = data::CombineInFolder(file, source, places[target].key);
        } else {
            const D2D1_RECT_F& r = places[target].rect;
            changed = data::MoveTile(file, folder, source, places[target].key, x - r.left >= (r.right - r.left) / 2);
        }
    } else if (target < 0 && Find(source) < 0 && !places.empty() && Inside(view, x, y)) {
        changed = data::MoveTile(file, folder, source, places.back().key, true);
    }
    if (changed) Log("tiles", "drag saved");
    Finish();
    if (changed) host.changed(closeFolder);
    else host.render();
}

// FinishPinDrag: whatever the preview moved slides from where it is drawn to where it now belongs.
void TileDrag::Finish() {
    if (previewed) {
        for (const auto& place : places) {
            auto move = moves.find(place.key);
            float x = move != moves.end() ? move->second.x.value : 0, y = move != moves.end() ? move->second.y.value : 0;
            from[place.key] = D2D1::Point2F(place.rect.left + x, place.rect.top + y);
        }
    }
    moves.clear();
    // Over before the capture goes: releasing it reports WM_CAPTURECHANGED at once.
    dragging = previewed = sourceFolder = false;
    source.clear();
    group.clear();
    pendingGroup.clear();
    pendingReorderKey.clear();
    pendingReorderAfter = false;
    edge = groupHold = reorderHold = 0;
    if (GetCapture() == owner) ReleaseCapture();
    if (ghost) ghost->Hide();
}

bool TileDrag::Cancel() {
    armed.clear();
    if (!dragging) return false;
    Finish();
    host.render();
    return true;
}

void TileDrag::Animate() {
    FrameClock::Instance().Run(this, [this](double seconds) {
        bool moving = false, scrolled = false;
        for (auto& [key, move] : moves) {
            scrolled = scrolled || move.x.Moving() || move.y.Moving();
            move.x.Step(seconds);
            move.y.Step(seconds);
            moving = moving || move.x.Moving() || move.y.Moving();
        }
        if (dragging && !pendingGroup.empty()) {
            groupHold += seconds;
            if (groupHold >= timing.folder) {
                group = pendingGroup;
                pendingGroup.clear();
                groupHold = 0;
                previewed = true;
                for (const auto& place : places) Slide(place.key, 0, 0);
                scrolled = true;
            }
        }
        if (dragging && !pendingReorderKey.empty()) {
            reorderHold += seconds;
            if (reorderHold >= timing.reorder) {
                const int target = Find(pendingReorderKey);
                const bool after = pendingReorderAfter;
                pendingReorderKey.clear();
                reorderHold = 0;
                if (target >= 0 && !SameKey(places[target].key, source)) {
                    ApplyReorder(target, after, Find(source));
                    scrolled = true;
                }
            }
        }
        // ScrollAtEdge: 7 DIP at a time within 28 of the grid's top or bottom, about as often as a drag reports.
        if (dragging && host.scroll) {
            float delta = last.y < view.top + 28 ? -7.f : last.y > view.bottom - 28 ? 7.f : 0.f;
            edge += seconds;
            if (delta != 0 && edge >= .05) {
                edge = 0;
                host.scroll(delta);
                Preview(last.x, last.y);
                scrolled = true;
            }
        } else if (dragging && host.turnPage) {
            int dir = last.y < view.top + kPageEdge ? -1 : last.y > view.bottom - kPageEdge ? 1 : 0;
            if (dir == 0) {
                edge = 0;
            } else {
                edge += seconds;
                if (edge >= kPageDwell) {
                    edge = 0;
                    if (host.turnPage(dir)) {
                        moves.clear();
                        group.clear();
                        pendingGroup.clear();
                        pendingReorderKey.clear();
                        groupHold = reorderHold = 0;
                        Preview(last.x, last.y);
                        scrolled = true;
                    }
                }
            }
        }
        if (scrolled && IsWindowVisible(owner)) host.render();
        return moving || (dragging && (host.scroll != nullptr || host.turnPage != nullptr || !pendingGroup.empty() || !pendingReorderKey.empty()));
    });
}

void TileDrag::Probe(size_t first, size_t second, bool combine) {
    if (first >= places.size() || second >= places.size()) return;
    source = places[first].key;
    sourceFolder = places[first].folder;
    dragging = true;
    previewed = false;
    const D2D1_RECT_F r = places[second].rect;
    float width = r.right - r.left, height = r.bottom - r.top;
    last = D2D1::Point2F(r.left + width * (combine ? .5f : .85f), r.top + height * (combine ? .4f : .5f));
    Preview(last.x, last.y, true);
    host.render();
}

}  // namespace otb
