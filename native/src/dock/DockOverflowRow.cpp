// Dock: which apps fit on the pill, and the "more" key's panel (C# DockHost.Refresh with DockLayout.Capacity).
#include "dock/Dock.h"

#include <algorithm>
#include <cmath>

namespace otb {

void Dock::SplitOverflow(float statusX) {
    items = all;
    hidden.clear();
    // DockLayout.Compute: what fits between the start piece (66 from the left) and the status pill, 12 apart.
    float fixed = appFirst + 22;
    size_t capacity = size_t(std::max(0.f, std::floor((std::max(fixed, statusX - MinimumApps(statusX) - 12) - fixed) / kAppPitch)));
    if (forcedCapacity) capacity = std::min(capacity, forcedCapacity);
    if (items.size() > capacity) {
        capacity = std::max(size_t(1), capacity);
        // The "more" key takes one of the places.
        hidden.assign(items.begin() + (capacity - 1), items.end());
        items.resize(capacity - 1);
    }
    moreX = appFirst + kAppPitch * float(items.size()) + kAppGroupGap;
    if (overflow) overflow->Update(OverflowEntries());
}

std::vector<DockOverflowPanel::Entry> Dock::OverflowEntries() const {
    std::vector<DockOverflowPanel::Entry> list;
    for (const auto& item : hidden) list.push_back({item.pin.name, DockIconSource(item.pin), DockIconIdentity(item.pin), !item.windows.empty()});
    return list;
}

RECT Dock::MoreKey() const {
    return AppColumn(moreX, kAppPitch);
}

void Dock::ToggleOverflow() {
    if (overflow && overflow->Visible()) {
        overflow->Close();
        return;
    }
    if (hidden.empty()) return;
    if (!overflow) {
        overflow.reset(new DockOverflowPanel());
        overflow->chosen = [this](size_t index, bool menu) {
            if (index >= hidden.size()) return;
            if (menu) AppMenu(hidden[index]);
            else ClickItem(hidden[index]);
        };
    }
    previews.Close();
    overflow->Open(OverflowEntries(), MoreKey());
}

void Dock::ProbeOverflow(size_t capacity) {
    forcedCapacity = capacity;
    Layout();
    DrawApps();
    if (capacity) ToggleOverflow();
    else if (overflow) overflow->Close();
}

}  // namespace otb
