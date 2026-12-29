// Dragging an app along the dock to reorder it (C# DockDragController with DockHost.PreviewAt / DropAt and
// ShellController.MoveDock / MoveDockGroup): the app's icon follows the pointer, its place stays dimmed and the others
// slide (160 ms) to where they would end up; across the divider it also pins or unpins. Releasing outside the dock or
// pressing Escape puts everything back. It starts only while the C# app is off, because the order and pins are its
// files (shell/DataStore). Away from the dock (DockWindowDrop) it opens the app's window there instead.
#include <windowsx.h>

#include <algorithm>

#include "core/Log.h"
#include "dock/Dock.h"
#include "ui/DockLook.h"
#include "core/RustFeatures.h"
#include "gfx/FrameClock.h"
#include "shell/AppWindows.h"
#include "shell/AppGroups.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr int kEscapeHotkey = 0x6174;
constexpr float kGhost = 42;
constexpr UINT_PTR kPlaceTimer = 0x6175;

bool SameKey(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }
void ReadDockDragTimings(double& slide, double& reorder, double& folder) {
    Json settings;
    data::Load(L"settings.json", settings);
    const int mode = int(settings["DragGroupingSpeed"].Number(2));
    if (mode <= 0) {
        slide = .28;
        reorder = .12;
        folder = .35;
    } else if (mode >= 2) {
        slide = .16;
        reorder = 0.;
        folder = 0.;
    } else {
        slide = .24;
        reorder = .09;
        folder = .26;
    }
}
}  // namespace

bool Dock::DragStart(int x, int y) {
    if (pressed < 0 || pressed >= int(items.size()) || !data::Writable()) return false;
    // SystemParameters.MinimumHorizontalDragDistance (DIPs) times the dock size, here in pixels: a click that moves a little
    // stays a click.
    float reach = apps.Scale();
    if (std::abs(x - dragOrigin.x) < GetSystemMetrics(SM_CXDRAG) * reach && std::abs(y - dragOrigin.y) < GetSystemMetrics(SM_CYDRAG) * reach) return false;
    dragKey = items[pressed].pin.key;
    presses.erase(PressKey(pressed));
    pressed = hover = -1;
    previews.Close();
    KillTimer(apps.Handle(), kTipTimer);
    HideTip();
    slides.clear();
    ReadDockDragTimings(dockSlideSec, dockReorderDwell, dockFolderDwell);
    preview = DockDrop{};
    pendingDockDrop = DockDrop{};
    pendingDockActive = false;
    dockDragHold = 0;
    FrameClock::Instance().Stop(&dockDragHold);
    if (!ghost) ghost.reset(new Surface(L"One TaskBar · drag", true));
    float scale = ghost->Scale();
    int size = int(kGhost * scale + .5f);
    POINT at;
    input::PointerPosition(&at);
    ghost->Place(at.x - size / 2, at.y - size / 2, size, size);
    for (const auto& item : items)
        if (SameKey(item.pin.key, dragKey))
            ghost->Draw([&](ID2D1DeviceContext* context) {
                if (PlaceOf(item.pin) == Place::Divider) {
                    Com<ID2D1SolidColorBrush> line;
                    context->CreateSolidColorBrush(dock_look::Ink(darkInk[1] ? 1.f : 0.f), line.Put());
                    if (line) context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(20.5f, 9, 21.5f, 33), .5f, .5f), line.Get());
                    return;
                }
                if (PlaceOf(item.pin) == Place::Folder || (PlaceOf(item.pin) == Place::Group && groups::IsFolder(item.pin.target)))
                    return DrawFolderIcon(context, item, D2D1::RectF(6, 6, 36, 36), .94f);
                if (auto* bitmap = Icons::Get(context, DockIconSource(item.pin), int(30 * scale * 1.08f + .5f), DockIconIdentity(item.pin)))
                    context->DrawBitmap(bitmap, D2D1::RectF(6, 6, 36, 36), .94f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            });
    ghost->Show();
    // The window that had the keyboard before the press shares the screen with a split.
    dropPartner = GetForegroundWindow();
    DWORD owner = 0;
    GetWindowThreadProcessId(dropPartner, &owner);
    if (owner == GetCurrentProcessId()) dropPartner = nullptr;
    dropPlan = {};
    RegisterHotKey(apps.Handle(), kEscapeHotkey, MOD_NOREPEAT, VK_ESCAPE);
    DrawApps();
    return true;
}

void Dock::DragMove() {
    if (!ghost) return;  // no drag was started
    POINT at;
    input::PointerPosition(&at);
    int size = ghost->PixelWidth();
    ghost->Place(at.x - size / 2, at.y - size / 2, size, size);
    auto sameDrop = [](const DockDrop& a, const DockDrop& b) {
        return a.inside == b.inside && a.pinned == b.pinned && a.folder == b.folder && SameKey(a.target, b.target) &&
               (a.folder || a.after == b.after);
    };
    DockDrop drop = DropAt(at);
    const double threshold = drop.folder ? dockFolderDwell : dockReorderDwell;
    if (!drop.inside || threshold <= 0.) {
        pendingDockActive = false;
        dockDragHold = 0;
        FrameClock::Instance().Stop(&dockDragHold);
        PreviewDrop(drop);
    } else if (sameDrop(preview, drop)) {
        pendingDockActive = false;
        dockDragHold = 0;
        FrameClock::Instance().Stop(&dockDragHold);
    } else if (!pendingDockActive || !sameDrop(pendingDockDrop, drop)) {
        pendingDockDrop = drop;
        pendingDockActive = true;
        dockDragHold = 0;
        FrameClock::Instance().Run(&dockDragHold, [this, threshold](double seconds) {
            if (dragKey.empty() || !pendingDockActive) return false;
            dockDragHold += seconds;
            if (dockDragHold >= threshold) {
                DockDrop ready = pendingDockDrop;
                pendingDockActive = false;
                dockDragHold = 0;
                PreviewDrop(ready);
                return false;
            }
            return true;
        });
    }
    if (drop.inside || !windowDrop) {
        dropPlan = {};
        if (dropPreview) dropPreview->Hide();
        return;
    }
    for (const auto& item : items)
        if (SameKey(item.pin.key, dragKey) && PlaceOf(item.pin) == Place::Divider) return;
    dropPlan = WindowDropPlan::At(at, dropPlan.kind);
    for (const auto& item : items) {
        if (!SameKey(item.pin.key, dragKey)) continue;
        if (!dropPreview) dropPreview.reset(new WindowDropPreview());
        dropPreview->Update(dropPlan, item.pin);
        // The icon stays above the preview.
        ghost->Show();
    }
}

Dock::DockDrop Dock::DropAt(POINT screen) const {
    DockDrop drop;
    POINT local = screen;
    ScreenToClient(apps.Handle(), &local);
    float scale = apps.Scale(), x = local.x / scale, y = local.y / scale;
    if (style::DockVertical()) {
        x = local.y / scale;
        y = 44 - local.x / scale;
    }
    // The C# margins around the apps canvas.
    if (x < -12 || x > appsWidth + 12 || y < -12 || y > 44 + 18) return drop;
    if(style::DexLowerBar() && (x<appFirst-10 || x>dexRow.right+8))return drop;
    bool hasPins = false, appSource = false;
    for (const auto& item : items) {
        hasPins = hasPins || item.pinned;
        if (item.pin.key == dragKey) appSource = PlaceOf(item.pin) == Place::None;
    }
    size_t firstSlot = 0, lastSlot = 0;
    drop.inside = true;
    // Slot centres as they stand (not the sliding neighbours): the nearest one, and which half of it.
    float best = 1e9f;
    for (size_t i = 0; i < items.size(); ++i) {
        // The windows of an app that stand side by side move as one.
        size_t last = i;
        while (last + 1 < items.size() && items[last + 1].further) ++last;
        const float left = ItemX(i), right = ItemX(last) + ItemWidth(last), centre = (left + right) / 2;
        const float distance = std::max(0.f, std::abs(x - centre) - (right - left) / 2);
        if (distance < best) {
            best = distance;
            firstSlot = i;
            lastSlot = last;
            drop.target = items[i].pin.key;
            drop.after = x >= centre;
            drop.pinned = items[i].pinned;
        }
        i = last;
    }
    // Past the last pin with nothing running after it, or into an empty group: the group itself.
    if (!hasPins && x < ItemX(0)) {
        drop.target.clear();
        drop.pinned = true;
    }
    if (appSource && !drop.target.empty() && !SameKey(dragKey, drop.target) && std::abs(y - 20) <= 13) {
        for (size_t i = firstSlot; i <= lastSlot; ++i) {
            const auto& pin = items[i].pin;
            if (pin.key != drop.target || std::abs(x - ItemX(i) - pitch / 2) > 10) continue;
            const auto kind = PlaceOf(pin);
            if (kind == Place::None || (kind == Place::Group && groups::IsFolder(pin.target) && groups::Of(pin.target).apps.size() < 24)) {
                drop.folder = true;
            }
            break;
        }
    }
    return drop;
}

std::vector<std::pair<std::wstring, bool>> Dock::Arranged(const DockDrop& drop) const {
    std::vector<std::pair<std::wstring, bool>> order;
    for (const auto& item : items)
        if (!item.further) order.emplace_back(item.pin.key, item.pinned);
    if (!drop.inside || drop.folder) return order;
    auto find = [&](const std::wstring& key) {
        return std::find_if(order.begin(), order.end(), [&](const auto& entry) { return SameKey(entry.first, key); });
    };
    auto from = find(dragKey);
    if (from == order.end() || (!drop.target.empty() && SameKey(drop.target, dragKey))) return order;
    auto moving = *from;
    order.erase(from);
    moving.second = drop.pinned;
    if (drop.target.empty()) {
        order.insert(drop.pinned ? order.begin() : order.end(), moving);
    } else {
        auto at = find(drop.target);
        if (at == order.end()) order.push_back(moving);
        else order.insert(at + (drop.after ? 1 : 0), moving);
    }
    std::stable_partition(order.begin(), order.end(), [](const auto& entry) { return entry.second; });
    return order;
}

void Dock::PreviewDrop(const DockDrop& drop) {
    if (preview.inside == drop.inside && preview.target == drop.target && preview.pinned == drop.pinned &&
        preview.folder == drop.folder && (drop.folder || preview.after == drop.after)) return;
    preview = drop;
    if (drop.folder) {
        FrameClock::Instance().Stop(&slides);
    FrameClock::Instance().Stop(&dockDragHold);
    pendingDockActive = false;
    pendingDockDrop = DockDrop{};
    dockDragHold = 0;
        slides.clear();
        DrawApps();
        return;
    }
    auto order = Arranged(drop);
    const size_t pins=std::count_if(order.begin(),order.end(),[](const auto& item){return item.second;});
    const float gap=style::DexLowerBar()?(pins>0&&pins<order.size()?dex::GroupGap:0):groupGap;
    float along = appFirst;
    for (size_t slot = 0; slot < order.size(); ++slot) {
        for (size_t i = 0; i < items.size(); ++i) {
            if (!SameKey(items[i].pin.key, order[slot].first)) continue;
            const float from = along;
            along += ItemWidth(i);
            if (items[i].further) continue;
            float target = from + (order[slot].second ? 0 : gap) - ItemX(i);
            auto found = slides.find(items[i].pin.key);
            if (found == slides.end()) {
                Tween still;
                still.value = still.to = 0;
                found = slides.emplace(items[i].pin.key, still).first;
            }
            if (found->second.to != target) found->second.Start(target, dockSlideSec, 1);
        }
    }
    FrameClock::Instance().Run(&slides, [this](double seconds) {
        bool moving = false;
        for (auto& [key, slide] : slides) {
            slide.Step(seconds);
            moving = moving || slide.Moving();
        }
        DrawApps();
        return moving;
    });
}

void Dock::ProbeDrag(int from, int to) {
    slides.clear();
    if (from < 0 || from >= int(items.size()) || to < 0 || to >= int(items.size())) {
        dragKey.clear();
        preview = DockDrop{};
        DrawApps();
        return;
    }
    dragKey = items[from].pin.key;
    DockDrop drop;
    drop.inside = drop.after = true;
    drop.target = items[to].pin.key;
    drop.pinned = items[to].pinned;
    PreviewDrop(drop);
}

void Dock::CommitPinDrop(bool commit, const std::wstring& key, const DockDrop& drop, const std::vector<std::pair<std::wstring, bool>>& order) {
    // The drag is over before the capture goes: releasing it reports WM_CAPTURECHANGED at once.
    dragKey.clear();
    UnregisterHotKey(apps.Handle(), kEscapeHotkey);
    if (GetCapture() == apps.Handle()) ReleaseCapture();
    if (ghost) ghost->Hide();
    if (dropPreview) dropPreview->Hide();
    FrameClock::Instance().Stop(&slides);
    FrameClock::Instance().Stop(&dockDragHold);
    pendingDockActive = false;
    pendingDockDrop = DockDrop{};
    dockDragHold = 0;
    if (commit && !drop.inside && windowDrop && dropPlan.Valid()) PlaceApp(key, dropPlan, dropPartner);
    dropPlan = {};
    std::vector<std::wstring> visible;
    for (const auto& item : items)
        if (!item.further) visible.push_back(item.pin.key);
    const Item* moving = nullptr;
    for (const auto& item : items)
        if (SameKey(item.pin.key, key)) moving = &item;
    bool changed = false;
    if (commit && drop.folder && moving) {
        changed = MergeApps(key, drop.target);
    } else if (commit && drop.inside && moving) {
        bool pinned = moving->pinned;
        for (const auto& entry : order)
            if (SameKey(entry.first, key)) pinned = entry.second;
        if (pinned != moving->pinned) {
            const Pin& pin = moving->pin;
            changed = data::SetDockPinned({pin.key, pin.name, pin.appId, pin.target, pin.executable}, pinned);
        }
        std::vector<std::wstring> next;
        for (const auto& entry : order) next.push_back(entry.first);
        changed = data::SetDockOrder(visible, next) || changed;
        Log("dock", std::string("drag ") + (changed ? "saved" : "unchanged"));
    }
    slides.clear();
    ReadDockDragTimings(dockSlideSec, dockReorderDwell, dockFolderDwell);
    preview = DockDrop{};
    pendingDockDrop = DockDrop{};
    pendingDockActive = false;
    dockDragHold = 0;
    FrameClock::Instance().Stop(&dockDragHold);
    if (changed) {
        ReloadDockOrder();
        ReloadPins();
    } else {
        DrawApps();
    }
}

void Dock::DragEnd(bool commit) {
    if (dragKey.empty()) return;
    std::wstring key = dragKey;
    DockDrop drop;
    if (commit) {
        POINT at;
        input::PointerPosition(&at);
        drop = DropAt(at);
        // WYSIWYG: merge on the dock only if the folder highlight actually activated after the dwell.
        if (drop.folder && dockFolderDwell > 0. && !(preview.folder && SameKey(preview.target, drop.target))) drop.folder = false;
    }
    auto order = Arranged(drop);
    CommitPinDrop(commit, key, drop, order);
}

void Dock::PlaceApp(const std::wstring& key, const WindowDropPlan& plan, HWND partner) {
    KillTimer(apps.Handle(), kPlaceTimer);
    pendingDrop = {key, plan, partner, 0};
    for (const auto& item : all) {
        if (!SameKey(item.pin.key, key)) continue;
        if (item.windows.empty()) LaunchApp(item.pin.appId, item.pin.target.empty() ? item.pin.executable : item.pin.target);
    }
    PlaceWindow(key);
}

// Places the pending app's window, or waits another 100 ms for it.
void Dock::PlaceWindow(const std::wstring& key) {
    HWND target = nullptr;
    for (const auto& item : all) {
        if (!SameKey(item.pin.key, key)) continue;
        for (HWND window : item.windows)
            if (IsWindow(window) && (!target || window == pendingDrop.partner)) target = window;
    }
    if (!target) {
        if (++pendingDrop.tries > 65) {
            KillTimer(apps.Handle(), kPlaceTimer);
            Log("window-drop", "no window to place");
            return;
        }
        SetTimer(apps.Handle(), kPlaceTimer, 100, nullptr);
        return;
    }
    KillTimer(apps.Handle(), kPlaceTimer);
    PutWindow(target, pendingDrop.partner, pendingDrop.plan);
}

void Dock::PullWindow(HWND window, POINT at, WindowPreviews::Pull what) {
    if (what == WindowPreviews::Pull::Move) {
        pullPlan = WindowDropPlan::At(at, pullPlan.kind);
        if (!dropPreview) dropPreview.reset(new WindowDropPreview());
        for (const auto& item : all)
            if (std::find(item.windows.begin(), item.windows.end(), window) != item.windows.end()) return dropPreview->Update(pullPlan, item.pin);
        return;
    }
    if (dropPreview) dropPreview->Hide();
    const WindowDropPlan plan = std::exchange(pullPlan, {});
    if (what != WindowPreviews::Pull::Drop || !plan.Valid()) return;
    otb_may_activate();
    PutWindow(window, GetForegroundWindow(), plan);
}

void Dock::PutWindow(HWND target, HWND partner, const WindowDropPlan& plan) {
    if (!CanArrangeWindow(target)) {
        SetForegroundWindow(target);
        Log("window-drop", "window cannot be resized");
        return;
    }
    // A split takes the window that had the keyboard to the other half, when it is a dock app on that monitor.
    bool other = false;
    if ((plan.kind == WindowDropPlan::Left || plan.kind == WindowDropPlan::Right) && partner != target && CanArrangeWindow(partner)) {
        for (const auto& item : all)
            other = other || std::find(item.windows.begin(), item.windows.end(), partner) != item.windows.end();
        MONITORINFO info{sizeof(info)};
        RECT both;
        other = other && GetMonitorInfoW(MonitorFromWindow(partner, MONITOR_DEFAULTTONEAREST), &info) && IntersectRect(&both, &info.rcWork, &plan.work);
    }
    ArrangeWindowTo(target, plan.bounds);
    if (other) ArrangeWindowTo(partner, plan.OtherHalf());
    if (IsIconic(target)) ShowWindow(target, SW_RESTORE);
    SetForegroundWindow(target);
    Log("window-drop", other ? "placed two" : "placed");
}

}  // namespace otb
