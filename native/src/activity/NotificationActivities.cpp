#include "activity/Activities.h"
#include "custom/LiveSources.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <map>
#include <set>

#include "activity/ClockApp.h"
#include "ui/ArtworkPalette.h"
#include "ui/MediaCard.h"
#include "ui/LiveActivityView.h"

namespace otb::activity {
namespace {
std::vector<Item> notices;
std::map<std::wstring, std::uint64_t> dismissed;

std::wstring Identity(const NotificationFeed::Item& item) {
    std::wstring app = item.appId;
    std::transform(app.begin(), app.end(), app.begin(), [](wchar_t c) { return std::towlower(c); });
    return L"notice:" + app + L":" + std::to_wstring(item.id);
}
double Luminance(D2D1_COLOR_F color) {
    auto linear = [](double value) { return value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4); };
    return .2126 * linear(color.r) + .7152 * linear(color.g) + .0722 * linear(color.b);
}
}  // namespace

void ObserveNotifications(const NotificationFeed::State& state) {
    std::vector<Item> next;
    std::set<std::wstring> seen;
    if (state.access == NotificationFeed::Access::Allowed) {
        for (const auto& notification : state.items) {
            if (notification.appId.empty() || !notification.live.Ongoing()) continue;
            const auto key = Identity(notification);
            if (!seen.insert(key).second) continue;
            const auto hidden = dismissed.find(key);
            if (hidden != dismissed.end() && hidden->second == notification.live.revision) continue;
            const auto old = std::find_if(notices.begin(), notices.end(), [&](const auto& item) { return item.key == key; });
            if (old != notices.end() && old->notice && old->notice->live.revision == notification.live.revision &&
                old->notice->title == notification.title && old->notice->body == notification.body &&
                old->notice->logo.Get() == notification.logo.Get() && old->notice->liveLogo.Get() == notification.liveLogo.Get()) {
                next.push_back(*old);
            } else {
                Item item;
                item.kind = Kind::External;
                item.running = false;  // Source events drive updates; do not manufacture countdowns or polling clocks.
                item.key = key;
                item.notice = std::make_shared<NotificationFeed::Item>(notification);
                const bool sameArt = old != notices.end() && old->notice && old->notice->logo.Get() == notification.logo.Get() && old->notice->liveLogo.Get() == notification.liveLogo.Get();
                item.artwork = sameArt ? old->artwork : std::make_shared<LiveActivityArtwork>();
                if (sameArt) {
                    item.accent = old->accent;
                    item.lightInk = old->lightInk;
                }
                const auto& icon = notification.liveLogo ? notification.liveLogo : notification.logo;
                if (icon && !sameArt) {
                    const auto color = ArtworkPalette::Read(icon.Get()).dominant;
                    auto byte = [](float value) { return UINT(std::clamp(int(std::lround(value * 255)), 0, 255)); };
                    item.accent = (byte(color.r) << 16) | (byte(color.g) << 8) | byte(color.b);
                    item.lightInk = Luminance(color) < .179;
                }
                next.push_back(std::move(item));
            }
            if (next.size() == 64) break;
        }
    }
    for (auto it = dismissed.begin(); it != dismissed.end();) {
        if (!seen.count(it->first)) it = dismissed.erase(it);
        else ++it;
    }
    bool changed = next.size() != notices.size();
    for (size_t i = 0; !changed && i < next.size(); ++i) changed = next[i].notice != notices[i].notice;
    notices = std::move(next);
    if (changed) NotifyChanged();
}

std::vector<Item> NotificationItems() { return notices; }
void ResetNotifications() {
    notices.clear();
    dismissed.clear();
}
void OpenItem(const Item& item) {
    if (item.notice) MediaCard::OpenApp(item.notice->appId);
    else if (Live(item.kind)) custom::OpenLive(item);
    else if (item.kind == Kind::Timer || item.kind == Kind::Stopwatch) clock_app::Open();
}
void DismissItem(const Item& item) {
    if (!item.notice) {
        Dismiss(item.kind);
        return;
    }
    dismissed[item.key] = item.notice->live.revision;
    notices.erase(std::remove_if(notices.begin(), notices.end(), [&](const auto& row) { return row.key == item.key; }), notices.end());
    NotifyChanged();
}
}  // namespace otb::activity
