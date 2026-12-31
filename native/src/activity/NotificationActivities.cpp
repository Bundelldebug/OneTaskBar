#include "activity/Activities.h"
#include "custom/LiveSources.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <map>
#include <set>

#include "activity/ClockApp.h"
#include "activity/NotificationActivityPolicy.h"
#include "activity/OrielActivities.h"
#include "shell/DataStore.h"
#include "system/NotificationActivation.h"
#include "ui/ArtworkPalette.h"
#include "ui/BudsSymbol.h"
#include "ui/MediaCard.h"
#include "ui/LiveActivityView.h"

namespace otb::activity {
namespace {
std::vector<Item> notices;
std::vector<Item> connections;
std::map<std::wstring, std::uint64_t> dismissed;
struct Lease { std::uint64_t revision = 0; ULONGLONG until = 0; };
std::map<std::wstring, Lease> leases;
constexpr ULONGLONG kEventLife = 10000;

INT64 UtcNow() {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    return (INT64(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}
std::uint64_t Revision(const NotificationFeed::Item& item) {
    if (item.live.Ongoing()) return item.live.revision;
    std::uint64_t hash = 1469598103934665603ull ^ std::uint64_t(item.created);
    for (const auto* text : {&item.title, &item.body}) {
        for (auto c : *text) hash = (hash ^ std::uint64_t(c)) * 1099511628211ull;
        hash = (hash ^ 0xFFFF) * 1099511628211ull;
    }
    return hash;
}
bool Enabled(const Json& settings) { return settings["ShowNowBar"].Bool(true) && !data::CSharpRunning(); }
void Schedule() {
    ULONGLONG next = 0;
    for (const auto* list : {&notices, &connections}) {
        for (const auto& item : *list) {
            const auto found = leases.find(item.key);
            if (found != leases.end() && found->second.until && (!next || found->second.until < next)) next = found->second.until;
        }
    }
    ArmNotificationExpiry(next);
}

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

static void ReconcileNotificationActivity(auto& next, bool& connectionChanged, auto& notification, auto& kind,
    const std::wstring& key) {
    const auto old = std::find_if(notices.begin(), notices.end(), [&](const auto& item) { return item.key == key; });
    if (old != notices.end() && old->notice && old->notice->live.revision == notification.live.revision &&
        old->notice->created == notification.created && old->notice->title == notification.title && old->notice->body == notification.body &&
        old->notice->logo.Get() == notification.logo.Get() && old->notice->liveLogo.Get() == notification.liveLogo.Get() &&
        old->notice->artwork.Get() == notification.artwork.Get() && old->notice->picture.Get() == notification.picture.Get()) {
        next.push_back(*old);
    } else {
        Item item;
        item.kind = kind;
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
    if (kind == Kind::Buds && !connections.empty()) {
        for (const auto& item : connections) leases.erase(item.key);
        connections.clear();
        connectionChanged = true;
    }
}

static bool IsNoisyNotificationSource(const NotificationFeed::Item& n, INT64 utc) {
    std::wstring app = n.appId;
    std::transform(app.begin(), app.end(), app.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    for (const wchar_t* blocked : {L"securityandmaintenance", L"autoplay", L"backgroundaccess", L"onedrive",
                                   L"skydrive", L"defender", L"windowsstore", L"xboxgamingoverlay", L"printdialog"}) {
        if (app.find(blocked) != std::wstring::npos) return true;
    }
    // Reject empty indeterminate progress toasts (often background system updaters) and stale (>20 min) reminders/alarms.
    if (n.live.kind == LiveNotification::Kind::Progress && n.live.progress < 0 && n.live.status.empty() && n.live.title.empty())
        return true;
    if ((n.live.kind == LiveNotification::Kind::Reminder || n.live.kind == LiveNotification::Kind::Alarm) &&
        n.created > 0 && (utc - n.created) / 10000 > 20LL * 60LL * 1000LL)
        return true;
    return false;
}

static void AddNotificationActivity(auto& state, auto& next, auto& seen, const Json& settings, const ULONGLONG& now,
    auto& utc, bool& connectionChanged) {
    for (const auto& notification : state.items) {
        Kind kind = Kind::External;
        const char* setting = nullptr;
        const bool device = DeviceNotice(notification, kind, setting);
        const bool transient = !notification.live.Ongoing();
        if (notification.appId.empty() || (transient && !device)) continue;
        if (!device && IsNoisyNotificationSource(notification, utc)) continue;
        const auto key = Identity(notification);
        if (!seen.insert(key).second) continue;
        const auto revision = Revision(notification);
        if (transient) {
            auto found = leases.find(key);
            if (found == leases.end()) {
                const auto age = (utc - notification.created) / 10000;
                const bool fresh = notification.created > 0 && age >= -2000 && age < INT64(kEventLife);
                found = leases.emplace(key, Lease{revision, fresh ? now + kEventLife - ULONGLONG(std::max<INT64>(0, age)) : 0}).first;
            } else if (found->second.revision != revision) {
                found->second = Lease{revision, now + kEventLife};
            }
            if (!found->second.until || found->second.until <= now) continue;
        } else {
            leases.erase(key);
        }
        if (device && (!Enabled(settings) || !settings[setting].Bool(true))) continue;
        const auto hidden = dismissed.find(key);
        if (hidden != dismissed.end() && hidden->second == revision) continue;
        ReconcileNotificationActivity(next, connectionChanged, notification, kind, key);
        if (next.size() == 64) break;
    }
}

void ObserveNotifications(const NotificationFeed::State& state) {
    oriel::ObserveCodes(state);
    std::vector<Item> next;
    std::set<std::wstring> seen;
    const auto settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    const auto now = GetTickCount64();
    const auto utc = UtcNow();
    bool connectionChanged = false;
    if (state.access == NotificationFeed::Access::Allowed) {
        AddNotificationActivity(state, next, seen, settings, now, utc, connectionChanged);
    }
    for (auto it = dismissed.begin(); it != dismissed.end();) {
        if (!seen.count(it->first)) it = dismissed.erase(it);
        else ++it;
    }
    for (auto it = leases.begin(); it != leases.end();) {
        if (it->first.rfind(L"notice:", 0) == 0 && !seen.count(it->first)) it = leases.erase(it);
        else ++it;
    }
    bool changed = connectionChanged || next.size() != notices.size();
    for (size_t i = 0; !changed && i < next.size(); ++i) changed = next[i].notice != notices[i].notice;
    notices = std::move(next);
    Schedule();
    if (changed) NotifyChanged();
}

std::vector<Item> NotificationItems() {
    if (notices.empty() && connections.empty()) return {};  // asked several times while the bar moves: no file is opened for it
    static Json cachedSettings;
    static FILETIME cachedWrite{};
    static ULONGLONG cachedAt = 0;
    const auto now = GetTickCount64();
    if (now - cachedAt >= 500 || cachedAt == 0) {
        cachedAt = now;
        const std::wstring path = LegacyDataFolder() + L"\\settings.json";
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) &&
            (info.ftLastWriteTime.dwLowDateTime != cachedWrite.dwLowDateTime ||
             info.ftLastWriteTime.dwHighDateTime != cachedWrite.dwHighDateTime)) {
            cachedWrite = info.ftLastWriteTime;
            cachedSettings = Json::ReadFile(path);
        }
    }
    const auto& settings = cachedSettings;
    std::vector<Item> result;
    const bool enabled = Enabled(settings);
    for (const auto* list : {&notices, &connections}) {
        for (const auto& item : *list) {
            Kind kind;
            const char* setting = nullptr;
            if (DeviceNotice(*item.notice, kind, setting) && (!enabled || !settings[setting].Bool(true))) continue;
            const auto lease = leases.find(item.key);
            if (lease != leases.end() && lease->second.until <= now) continue;
            result.push_back(item);
        }
    }
    return result;
}
bool OwnsNotification(const NotificationFeed::Item& notice) {
    Kind kind;
    const char* setting = nullptr;
    if (!DeviceNotice(notice, kind, setting)) return false;
    const auto items = NotificationItems();
    const auto key = Identity(notice);
    return std::any_of(items.begin(), items.end(), [&](const auto& item) { return item.key == key; });
}
bool BudsConnected(const std::wstring& name, const std::wstring& detail) {
    const auto settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    if (!Enabled(settings) || !settings["LiveBuds"].Bool(true) || !IsBudsName(name)) return false;
    const auto now = GetTickCount64();
    for (const auto& item : notices) {
        const auto lease = leases.find(item.key);
        if (item.kind == Kind::Buds && (lease == leases.end() || lease->second.until > now)) return true;
    }
    NotificationFeed::Item event;
    event.app = L"Galaxy Buds";
    event.appId = L"SAMSUNGELECTRONICSCO.LTD.GalaxyBuds_3c1yjt4zspk6g!App";
    event.title = name;
    event.body = detail.empty() ? L"연결됨" : detail;
    event.created = UtcNow();
    std::wstring normalized;
    for (auto c : name) if (!iswspace(c)) normalized += wchar_t(towlower(c));
    Item item;
    item.kind = Kind::Buds;
    item.running = false;
    item.key = L"buds:connected:" + normalized;
    item.notice = std::make_shared<NotificationFeed::Item>(std::move(event));
    item.artwork = std::make_shared<LiveActivityArtwork>();
    item.accent = Colour(Kind::Buds);
    for (const auto& old : connections) leases.erase(old.key);
    connections.clear();
    leases[item.key] = Lease{Revision(*item.notice), now + kEventLife};
    connections.push_back(std::move(item));
    Schedule();
    NotifyChanged();
    return true;
}
void ExpireNotifications() {
    const auto now = GetTickCount64();
    bool changed = false;
    for (auto* list : {&notices, &connections}) {
        const auto before = list->size();
        list->erase(std::remove_if(list->begin(), list->end(), [&](const auto& item) {
            const auto found = leases.find(item.key);
            return found != leases.end() && found->second.until <= now;
        }), list->end());
        changed = changed || before != list->size();
    }
    for (auto it = leases.begin(); it != leases.end();) {
        if (it->first.rfind(L"buds:connected:", 0) == 0 && it->second.until <= now) it = leases.erase(it);
        else ++it;
    }
    Schedule();
    if (changed) NotifyChanged();
}
void ResetNotifications() {
    ArmNotificationExpiry(0);
    notices.clear();
    connections.clear();
    dismissed.clear();
    leases.clear();
}
void OpenItem(const Item& item) {
    if (openSourceWindow && openSourceWindow(item)) return;
    if (oriel::Open(item)) return;
    if (item.notice) {
        if (item.notice->id != 0) (item.kind == Kind::InternetHelper ? activation::OpenAction : activation::Open)(*item.notice);
        else MediaCard::OpenApp(item.notice->appId);
    } else if (Live(item.kind)) custom::OpenLive(item);
    else if (item.kind == Kind::Timer || item.kind == Kind::Stopwatch) clock_app::Open();
}
void DismissItem(const Item& item) {
    if (oriel::Dismiss(item)) return;
    if (!item.notice) {
        Dismiss(item.kind);
        return;
    }
    if (item.key.rfind(L"notice:", 0) == 0) dismissed[item.key] = Revision(*item.notice);
    notices.erase(std::remove_if(notices.begin(), notices.end(), [&](const auto& row) { return row.key == item.key; }), notices.end());
    connections.erase(std::remove_if(connections.begin(), connections.end(), [&](const auto& row) { return row.key == item.key; }), connections.end());
    if (item.key.rfind(L"buds:connected:", 0) == 0) leases.erase(item.key);
    Schedule();
    NotifyChanged();
}
}  // namespace otb::activity
