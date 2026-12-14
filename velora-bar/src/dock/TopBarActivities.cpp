#include "dock/TopBar.h"

#include <algorithm>
#include "core/Json.h"
#include "dock/LiveActivityDrop.h"
#include "dock/MediaDrop.h"
#include "ui/Draw.h"
#include "ui/Style.h"
#include "ui/GlassMenu.h"
#include "ui/LiveActivityView.h"
#include "ui/TouchInput.h"

namespace otb {
std::wstring LegacyDataFolder();
namespace { constexpr int kActivity = 1000, kMoreActivities = 2000; }
void TopBar::UpdateActivitySlots(int& autoExpandIndex, std::wstring& autoExpandKey) {
    autoExpandedBuds.insert(autoExpandKey);
    const auto item = activities[size_t(autoExpandIndex)];
    RECT bounds{};
    GetWindowRect(right->Handle(), &bounds);
    float center = float(bounds.left + bounds.right) / 2;
    if (!activityDrop) activityDrop = std::make_unique<LiveActivityDrop>();
    activityDrop->SetOwnedArea([this](POINT at) { return Contains(at); });
    activityDrop->companionPixels=0;
    if(style::companionBar){
        const RECT slot=CompanionSlotBounds();
        if(!IsRectEmpty(&slot)){
            center=(slot.left+slot.right)*.5f;
            activityDrop->companionPixels=float(slot.right-slot.left);
            activityDrop->openWithoutFocus=true;
            if(!glanceReturnAt)glanceReturnTo=glanceKey;
            glanceReturnAt=GetTickCount64()+5500;
            glanceKey=activity::Key(item);
            AnimateGlance();
        }
    }
    activityDrop->Show(item, center);
}

void TopBar::ReadActivities() {
    activities = (style::companionBar || Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["ShowNowBar"].Bool(true)) ? activity::List() : std::vector<activity::Item>{};
    std::set<std::wstring> activeKeys;
    int autoExpandIndex = -1;
    std::wstring autoExpandKey;
    for (size_t i = 0; i < activities.size(); ++i) {
        const auto key = activity::Key(activities[i]);
        activeKeys.insert(key);
        if (activities[i].kind == activity::Kind::Buds && autoExpandIndex < 0 && !autoExpandedBuds.count(key)) {
            autoExpandIndex = int(i);
            autoExpandKey = key;
        }
    }
    for (auto it = autoExpandedBuds.begin(); it != autoExpandedBuds.end();) {
        if (!activeKeys.count(*it)) it = autoExpandedBuds.erase(it);
        else ++it;
    }
    if (autoExpandIndex >= 0 && right && IsWindowVisible(right->Handle()) && !HomeInMotion() && !concealed && (!drop || !drop->Visible()) &&
        (!activityDrop || !activityDrop->Visible())) {
        UpdateActivitySlots(autoExpandIndex, autoExpandKey);
    }
}
void TopBar::AddActivities(float& x, float screenWidth) {
    const float budget = std::clamp(screenWidth / 2 - 360.f, 72.f, 450.f);
    float used = 0;
    size_t i = 0;
    for (; i < activities.size() && i < 3; ++i) {
        const auto text = live_view::CompactText(activities[i]);
        const float width = std::clamp(draw::TextWidth(text, 11, DWRITE_FONT_WEIGHT_NORMAL) + 42, 72.f, 146.f);
        const float more = i + 1 < activities.size() ? 30.f : 0.f;
        if (i && used + width + more > budget) break;
        const float actual = std::min(width, budget - used - more);
        parts.push_back({kActivity + int(i), x, actual});
        x += actual;
        used += actual;
    }
    if (i < activities.size()) {
        parts.push_back({kMoreActivities, x, 30});
        x += 30;
    }
}
bool TopBar::DrawActivityPart(ID2D1DeviceContext* context, const Part& part, float cy) {
    if (part.id < kActivity) return false;
    const auto rect = D2D1::RectF(part.left + 2, 2, part.left + part.width - 2, Height() - 2);
    if (part.id == kMoreActivities) {
        draw::Label(context, L"···", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, rect, Ink(1), false);
        return true;
    }
    const size_t i = size_t(part.id - kActivity);
    if (i >= activities.size()) return true;
    const auto& item = activities[i];
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(live_view::Background(item), brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(rect, 10, 10), brush.Get());
    if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) live_view::ClockSurface(context, rect, 10);
    live_view::Icon(context, item, D2D1::RectF(rect.left + 6, cy - 7, rect.left + 20, cy + 7));
    draw::Label(context, live_view::CompactText(item), 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(rect.left + 26, rect.top, rect.right - 6, rect.bottom), live_view::Ink(item), false);
    return true;
}
bool TopBar::OpenActivityDrop(int& id, size_t& selected) {
    if (selected >= activities.size()) return true;
    const auto item = activities[selected];
    if (drop) drop->Close();
    if (activity::DirectPress(item.kind)) {
        if (activityDrop && activityDrop->Visible()) activityDrop->Close();
        activity::OpenItem(item);
        if (item.kind == activity::Kind::InternetHelper) activity::DismissItem(item);
        return true;
    }
    if (activityDrop && activityDrop->Visible() && activityDrop->SourceKey() == activity::Key(item)) {
        activityDrop->Close();
        return true;
    }
    RECT bounds{};
    GetWindowRect(right->Handle(), &bounds);
    float center = float(bounds.left + bounds.right) / 2;
    for (const auto& part : parts) if (part.id == id) center = float(bounds.left) + (part.left + part.width / 2) * right->Scale();
    if (style::companionBar && glance->Visible()) { GetWindowRect(glance->Handle(), &bounds); center = float(bounds.left + bounds.right) / 2; }
    if (activityDrop && activityDrop->Visible()) {
        if (!previousActivityDrop) previousActivityDrop = std::make_unique<LiveActivityDrop>();
        previousActivityDrop->HideNow();
        previousActivityDrop->SetOwnedArea([this](POINT at) { return Contains(at); });
        previousActivityDrop->openWithoutFocus=style::companionBar && glanceHoverOpening;
        previousActivityDrop->companionPixels=style::companionBar && glance->VisibleFootprint(bounds)?float(bounds.right-bounds.left):0;
        previousActivityDrop->Show(item, center, activityDrop.get());
        activityDrop.swap(previousActivityDrop);
    } else {
        if (previousActivityDrop) previousActivityDrop->HideNow();
        if (!activityDrop) activityDrop = std::make_unique<LiveActivityDrop>();
        activityDrop->SetOwnedArea([this](POINT at) { return Contains(at); });
        activityDrop->openWithoutFocus=style::companionBar && glanceHoverOpening;
        activityDrop->companionPixels=style::companionBar && glance->VisibleFootprint(bounds)?float(bounds.right-bounds.left):0;
        activityDrop->Show(item, center);
    }
    return true;
}

bool TopBar::PressActivity(int id) {
    if (id < kActivity) return false;
    size_t selected = size_t(id - kActivity);
    if (id == kMoreActivities) {
        std::vector<GlassMenuItem> entries;
        std::vector<std::wstring> keys;
        for (const auto& item : activities) {
            entries.push_back({int(entries.size() + 1), live_view::Title(item) + L" · " + live_view::CompactText(item)});
            keys.push_back(activity::Key(item));
        }
        POINT point{};
        input::PointerPosition(&point);
        const int choice = glass_menu::Run(entries, point) - 1;
        if (choice < 0 || choice >= int(keys.size())) return true;
        ReadActivities();
        const auto found = std::find_if(activities.begin(), activities.end(), [&](const auto& item) { return activity::Key(item) == keys[size_t(choice)]; });
        if (found == activities.end()) return true;
        selected = size_t(found - activities.begin());
    }
    return OpenActivityDrop(id, selected);
}

bool TopBar::ActivityFlightTarget(const std::wstring& key, HMONITOR on, RECT& rect, HWND& owner) const {
    if (concealed || key.empty()) return false;
    auto visible = [&](HWND w) { return w && IsWindowVisible(w) && MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == on; };
    if (style::companionBar && !HomeInMotion() && glance && glanceKey == key && visible(glance->Handle())) {
        owner = glance->Handle();
        return glance->VisibleFootprint(rect) && !IsRectEmpty(&rect);
    }
    if (!right || !visible(right->Handle())) return false;
    for (const auto& part : parts) {
        if (part.id < kActivity || part.id >= kMoreActivities || size_t(part.id - kActivity) >= activities.size()) continue;
        if (activity::Key(activities[size_t(part.id - kActivity)]) != key) continue;
        owner = right->Handle();
        RECT bounds{};
        if (!GetWindowRect(owner, &bounds)) return false;
        const float scale = right->Scale();
        rect = {bounds.left + LONG((part.left + 2) * scale), bounds.top + LONG(2 * scale),
                bounds.left + LONG((part.left + part.width - 2) * scale), bounds.top + LONG((Height() - 2) * scale)};
        return !IsRectEmpty(&rect);
    }
    return false; // An overflow menu or another glance is not this activity.
}

void TopBar::HideActivities() {
    if (activityDrop) activityDrop->HideNow();
    if (previousActivityDrop) previousActivityDrop->HideNow();
}
}  // namespace otb
