// Dock: apps with their names beside the icon (DockCombine). otb_row_plan says how wide a name may be and which apps keep
// one button; the row is made from that. Icons alone stay the default, and the side docks and the Dex bar always have them.
#include <algorithm>

#include "core/RustFeatures.h"
#include "dock/Dock.h"
#include "ui/Draw.h"
#include "ui/DockLook.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr float kLabelLeft = 42, kLabelRight = 11, kLabelSize = 12.f;
}

size_t Dock::SeenAt(HWND window) const { return size_t(std::find(windowOrder.begin(), windowOrder.end(), window) - windowOrder.begin()); }

void Dock::SplitWindows(float room) {
    std::vector<uint32_t> counts;
    for (const auto& item : all) counts.push_back(uint32_t(item.windows.size()));
    const auto together = std::make_unique<bool[]>(counts.size() + 1);
    const float width = otb_row_plan(counts.data(), counts.size(), room, pitch, combine, together.get());
    std::erase_if(windowOrder, [this](HWND window) {
        return std::none_of(all.begin(), all.end(), [window](const Item& item) { return std::find(item.windows.begin(), item.windows.end(), window) != item.windows.end(); });
    });
    // Windows lists the front window first, so newcomers are taken from the back.
    for (const auto& item : all)
        for (auto window = item.windows.rbegin(); window != item.windows.rend(); ++window)
            if (SeenAt(*window) == windowOrder.size()) windowOrder.push_back(*window);
    items.clear();
    for (size_t i = 0; i < all.size(); ++i) {
        Item item = all[i];
        item.width = item.windows.empty() ? 0 : width;
        if (width <= 0 || together[i]) {
            items.push_back(std::move(item));
            continue;
        }
        // In the order they were first seen in: a window that comes forward must not move its button.
        std::vector<HWND> windows = item.windows;
        std::stable_sort(windows.begin(), windows.end(), [this](HWND a, HWND b) { return SeenAt(a) < SeenAt(b); });
        for (HWND window : windows) {
            item.windows = {window};
            items.push_back(item);
            item.further = true;
        }
    }
}

float Dock::RowWidth(size_t count) const {
    float width = 0;
    for (size_t i = 0; i < count; ++i) width += ItemWidth(i);
    return width;
}

std::wstring Dock::LabelOf(const Item& item) const {
    if (item.width <= 0 || PlaceOf(item.pin) == Place::Divider) return {};
    // Several windows in one button carry the app's name.
    if (item.windows.size() != 1) return item.pin.name;
    wchar_t title[160] = L"";
    InternalGetWindowText(item.windows.front(), title, 160);
    return title[0] ? title : item.pin.name;
}

void Dock::DrawLabel(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush, const Item& item, float x, float fade, bool hot) const {
    const bool front = std::find(item.windows.begin(), item.windows.end(), foreground) != item.windows.end();
    const float dark = darkInk[1] ? 1.f : 0.f;
    // Dark ink lies on a light dock, where the same share of it shows less.
    const D2D1_COLOR_F ink = dock_look::Ink(dark);
    const float strength = (front ? .15f : hot ? .10f : .05f) * (ink.r < .5f ? 1.15f : 1.f);
    brush->SetColor(dock_look::Ink(dark, strength * fade));
    context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x + 2, 3, x + item.width - 2, 41), 13, 13), brush);
    brush->SetColor(ink);
    const std::wstring label = LabelOf(item);
    draw::VerbatimLabel(context, label, kLabelSize, front ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                        D2D1::RectF(x + kLabelLeft, 5, x + item.width - kLabelRight, 35), dock_look::Ink(dark, (front ? 1.f : .86f) * fade));
}

}  // namespace otb
