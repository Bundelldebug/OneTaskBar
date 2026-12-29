// The settings window without a pointer: Tab and the arrows go from one control to the next with a line round it (the
// page scrolls along), Enter or Space presses it, left and right turn a slider. Screen readers get the same controls.
#include <algorithm>

#include "settings/SettingsLayout.h"
#include "settings/SettingsPaint.h"
#include "settings/SettingsWindow.h"
#include "ui/Access.h"
#include "ui/Loc.h"

namespace otb {

using namespace settings;
using namespace settings::layout;

namespace {
constexpr Key kNowhere{nullptr, 0};
}

void SettingsWindow::OfferAccess() {
    access::Offer(
        surface.Handle(), [this] { return AccessParts(); },
        [this](int id) {
            const auto known = std::find_if(partIds.begin(), partIds.end(), [id](const auto& each) { return each.second == id; });
            if (known != partIds.end()) PressKey(known->first);
        });
}

// What can be used now: with a list open only its lines, and nothing that only takes presses beside it.
std::vector<const Spot*> SettingsWindow::Stops() const {
    std::vector<const Spot*> stops;
    if (closing >= 0 || !surface.Visible()) return stops;
    for (const Spot& spot : spots) {
        if (!spot.click && !spot.drag && !spot.field) continue;
        if (view.combo && !(IsDropLine(spot.key))) continue;
        if (spot.rect.bottom - spot.rect.top < 6 || spot.rect.right - spot.rect.left < 6) continue;
        stops.push_back(&spot);
    }
    return stops;
}

std::vector<access::Part> SettingsWindow::AccessParts() {
    std::vector<access::Part> parts;
    if (!named) Render();
    RECT window{};
    GetWindowRect(surface.Handle(), &window);
    const float scale = surface.Scale();
    for (const Spot* spot : Stops()) {
        access::Part part;
        part.id = partIds.try_emplace(spot->key, int(partIds.size()) + 1).first->second;
        part.kind = spot->on >= 0 ? access::kSwitch : access::kButton;
        part.state = (spot->on > 0 ? access::kOn : 0) | (spot->key == keyed ? access::kFocused : 0);
        part.name = spot->name;
        part.at = {window.left + LONG(spot->rect.left * scale), window.top + LONG(spot->rect.top * scale), window.left + LONG(spot->rect.right * scale),
                   window.top + LONG(spot->rect.bottom * scale)};
        parts.push_back(std::move(part));
    }
    return parts;
}

void SettingsWindow::PressKey(Key key) {
    const auto stops = Stops();
    const auto at = std::find_if(stops.begin(), stops.end(), [&](const Spot* spot) { return spot->key == key; });
    if (at == stops.end()) return;
    if ((*at)->field) return Focus((*at)->field);
    const auto click = (*at)->click;  // it redraws, which rebuilds the spots
    if (click) click();
    if (surface.Visible()) Animate();
}

// The page moves so that what the keyboard is on is whole; true when it moved.
bool SettingsWindow::ScrollPage(float by) {
    const float limit = std::max(0.f, pageExtent - (BodyBottom() - kBody)), next = std::clamp(pageScroll.value + by, 0.f, limit);
    if (std::abs(next - pageScroll.value) < 1) return false;
    pageScroll = Tween{};
    pageScroll.value = pageScroll.from = pageScroll.to = next;
    Render();
    return true;
}

void SettingsWindow::StepKeyed(int by) {
    const float bodyBottom = BodyBottom();
    const auto onPage = [bodyBottom](const Spot* spot) { return spot->rect.left >= kPageLeft - 2 && spot->rect.top >= kBody - 2 && spot->rect.bottom <= bodyBottom + 2; };
    auto stops = Stops();
    if (stops.empty()) return;
    const auto find = [&] { return std::find_if(stops.begin(), stops.end(), [this](const Spot* spot) { return spot->key == keyed; }); };
    auto at = find();
    // At the edge of what is drawn of the page there is more of it first.
    if (!view.combo && at != stops.end() && onPage(*at)) {
        const auto next = by > 0 ? std::next(at) : at == stops.begin() ? stops.end() : std::prev(at);
        // Not so far that the control it is on leaves the page: what comes after it would be passed over.
        const float room = by > 0 ? (*at)->rect.top - kBody - 8 : bodyBottom - (*at)->rect.bottom - 8;
        if ((next == stops.end() || !onPage(*next)) && ScrollPage(float(by) * std::clamp(room, 40.f, 220.f))) {
            stops = Stops();
            at = find();
            if (at == stops.end()) {
                at = std::find_if(stops.begin(), stops.end(), onPage);
                if (at != stops.end()) keyed = (*at)->key;
                by = 0;
            }
        }
    }
    if (at == stops.end()) {
        keyed = by < 0 ? stops.back()->key : stops.front()->key;
    } else if (by) {
        const int count = int(stops.size()), index = (int(at - stops.begin()) + by + count) % count;
        const bool entered = !view.combo && !onPage(*at) && onPage(stops[size_t(index)]);
        keyed = stops[size_t(index)]->key;
        // Into the page from beside it: at its beginning, or at its end when going back.
        if (entered && ScrollPage(by > 0 ? -1e6f : 1e6f)) {
            stops = Stops();
            if (by > 0) {
                const auto first = std::find_if(stops.begin(), stops.end(), onPage);
                if (first != stops.end()) keyed = (*first)->key;
            } else {
                const auto last = std::find_if(stops.rbegin(), stops.rend(), onPage);
                if (last != stops.rend()) keyed = (*last)->key;
            }
        }
    }
    // Cut off by the edge of the page: the rest of it comes in.
    stops = Stops();
    at = find();
    if (!view.combo && at != stops.end() && onPage(*at)) {
        if ((*at)->rect.bottom > bodyBottom - 3) ScrollPage(56);
        else if ((*at)->rect.top < kBody + 3) ScrollPage(-56);
        stops = Stops();
        at = find();
    }
    TextField* field = at != stops.end() ? (*at)->field : nullptr;
    if (field != focused) Focus(field);
    Render();
    const auto known = partIds.find(keyed);
    access::Tell(surface.Handle(), known == partIds.end() ? -1 : known->second);
}

bool SettingsWindow::KeyedMessage(WPARAM key) {
    const bool typing = focused != nullptr;
    if (key == VK_TAB) {
        if (typing && focused->Composing()) return false;
        StepKeyed(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
        return true;
    }
    if (typing) return false;
    if (key == VK_DOWN || key == VK_UP) {
        StepKeyed(key == VK_DOWN ? 1 : -1);
        return true;
    }
    if (keyed == kNowhere) return false;
    const auto stops = Stops();
    const auto at = std::find_if(stops.begin(), stops.end(), [this](const Spot* spot) { return spot->key == keyed; });
    if (at == stops.end()) return false;
    if ((key == VK_LEFT || key == VK_RIGHT) && (*at)->nudge) {
        const auto nudge = (*at)->nudge;
        nudge(key == VK_LEFT ? -1 : 1);
        Render();
        return true;
    }
    if (key == VK_RETURN || key == VK_SPACE) {
        const bool list = view.combo != nullptr;
        const Key box = keyed;
        PressKey(keyed);
        // A list that opened takes the keyboard to the line that is chosen; one that closed gives it back.
        if (!list && view.combo) {
            comboFrom = box;
            Render();
            for (const Spot* spot : Stops())
                if (keyed == box || spot->on > 0) keyed = spot->key;
        } else if (list && !view.combo) {
            keyed = comboFrom;
        }
        Render();
        return true;
    }
    return false;
}

void SettingsWindow::ForgetKeyed() { keyed = kNowhere; }

void SettingsWindow::DrawKeyed(ID2D1DeviceContext* context) {
    if (keyed == kNowhere) return;
    for (const Spot* spot : Stops()) {
        if (spot->key != keyed) continue;
        const auto box = D2D1::RectF(spot->rect.left - 2, spot->rect.top - 2, spot->rect.right + 2, spot->rect.bottom + 2);
        Stroke(context, box, std::min(16.f, (box.bottom - box.top) / 2), palette.accent, 2.2f);
    }
}

}  // namespace otb
