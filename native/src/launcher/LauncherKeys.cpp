// The panels without a pointer: Tab goes from one button to the next with a line round it, Enter or Space presses it, and
// screen readers are told what is there and where the keyboard is.
#include <algorithm>

#include "launcher/LauncherPanel.h"
#include "gfx/Colours.h"
#include "ui/Access.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

namespace {
// Cut off to a sliver by the edge of its list: not a place to stop at.
bool Seen(const D2D1_RECT_F& at) { return at.right - at.left > 6 && at.bottom - at.top > 6; }
}  // namespace

void LauncherPanel::OfferAccess() {
    access::Offer(
        surface.Handle(), [this] { return AccessParts(); },
        [this](int id) {
            if (!closing && Visible() && Enabled(id)) Pressed(id);
        });
}

std::vector<access::Part> LauncherPanel::AccessParts() {
    std::vector<access::Part> parts;
    if (closing || !surface.Visible()) return parts;
    // Drawn before anybody asked, the buttons have no names yet.
    if (!named) Render();
    RECT window{};
    GetWindowRect(surface.Handle(), &window);
    const float scale = surface.Scale();
    for (const auto& spot : spots) {
        if (!Seen(spot.rect) || std::any_of(parts.begin(), parts.end(), [&](const auto& part) { return part.id == spot.id; })) continue;
        access::Part part;
        part.id = spot.id;
        const auto name = names.find(spot.id);
        part.name = SpotName(spot.id);
        if (part.name.empty() && name != names.end()) part.name = name->second;
        const auto on = Switched(spot.id);
        part.kind = on ? access::kSwitch : access::kButton;
        part.state = (on && *on ? access::kOn : 0) | (Enabled(spot.id) ? 0 : access::kDisabled) | (spot.id == keyed ? access::kFocused : 0);
        part.at = {window.left + LONG(spot.rect.left * scale), window.top + LONG((spot.rect.top + originY) * scale), window.left + LONG(spot.rect.right * scale),
                   window.top + LONG((spot.rect.bottom + originY) * scale)};
        parts.push_back(std::move(part));
    }
    return parts;
}

void LauncherPanel::MoveKeyed(bool back) {
    std::vector<int> stops;
    for (const auto& spot : spots)
        if (Seen(spot.rect) && Enabled(spot.id) && std::find(stops.begin(), stops.end(), spot.id) == stops.end()) stops.push_back(spot.id);
    if (stops.empty()) return;
    const auto at = std::find(stops.begin(), stops.end(), keyed);
    if (at == stops.end()) keyed = back ? stops.back() : stops.front();
    else if (back) keyed = at == stops.begin() ? stops.back() : *std::prev(at);
    else keyed = std::next(at) == stops.end() ? stops.front() : *std::next(at);
    Render();
    access::Tell(surface.Handle(), keyed);
}

bool LauncherPanel::KeyedMessage(UINT message, WPARAM key) {
    if (message == WM_CHAR && keySwallowed) {
        keySwallowed = false;
        return key == VK_SPACE || key == VK_RETURN || key == VK_TAB;
    }
    if (message != WM_KEYDOWN) return false;
    keySwallowed = false;
    if (key == VK_TAB && !(GetKeyState(VK_CONTROL) & 0x8000)) {
        MoveKeyed(GetKeyState(VK_SHIFT) < 0);
        keySwallowed = true;
        return true;
    }
    if (keyed == kNone) return false;
    if (key == VK_RETURN || key == VK_SPACE) {
        const int id = keyed;
        keySwallowed = true;
        if (Enabled(id)) Pressed(id);
        // The press may have closed the panel or shown another list; the line stays only where the button still is.
        if (surface.Visible() && !closing) Render();
        return true;
    }
    if (key == VK_APPS || (key == VK_F10 && GetKeyState(VK_SHIFT) < 0)) {
        Context(keyed);
        return true;
    }
    // Any other key belongs to the panel again (typing in its field, its own arrows).
    if (key != VK_SHIFT && key != VK_CONTROL && key != VK_MENU) ForgetKeyed();
    return false;
}

void LauncherPanel::ForgetKeyed() {
    if (keyed == kNone) return;
    keyed = kNone;
    if (surface.Visible() && !closing) RenderSoon();
}

void LauncherPanel::DrawKeyed(ID2D1DeviceContext* context) {
    if (keyed == kNone) return;
    const auto at = std::find_if(spots.begin(), spots.end(), [this](const auto& spot) { return spot.id == keyed; });
    if (at == spots.end() || !Seen(at->rect)) {
        keyed = kNone;
        return;
    }
    const D2D1_RECT_F box = D2D1::RectF(at->rect.left - 1, at->rect.top - 1, at->rect.right + 1, at->rect.bottom + 1);
    const float round = std::min(14.f, std::min(box.right - box.left, box.bottom - box.top) / 2);
    Com<ID2D1SolidColorBrush> line;
    // A dark line under the light one keeps it visible on any face.
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack, .45f), line.Put());
    if (!line) return;
    context->DrawRoundedRectangle(D2D1::RoundedRect(box, round, round), line.Get(), 3.5f);
    line->SetColor(D2D1::ColorF(colour::kKeyFocus));
    context->DrawRoundedRectangle(D2D1::RoundedRect(box, round, round), line.Get(), 2);
}

}  // namespace otb
