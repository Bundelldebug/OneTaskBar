#include "shell/AppGroups.h"

#include <map>
#include <sstream>

#include "core/Log.h"
#include "core/RustFeatures.h"
#include "shell/AppWindows.h"

namespace otb::groups {

namespace {
constexpr wchar_t kField = 0x1f;
std::map<std::wstring, Group> kept;

std::wstring File() { return DataFolder() + L"\\groups.json"; }

App AppFrom(const std::wstring& row) {
    std::vector<std::wstring> parts{L""};
    for (wchar_t c : row) {
        if (c == kField) parts.emplace_back();
        else parts.back() += c;
    }
    parts.resize(5);
    App app;
    app.pin.name = parts[0];
    app.pin.appId = parts[1];
    app.pin.target = parts[2];
    app.pin.executable = parts[3];
    app.pin.key = app.pin.Identity();
    app.program = parts[4];
    return app;
}

bool Change(const std::wstring& id, int what, size_t index, const std::wstring& text) {
    const std::wstring file = File();
    const bool changed = otb_group_change(file.data(), file.size(), id.data(), id.size(), what, index, text.data(), text.size());
    kept.clear();
    return changed;
}
}  // namespace

void Forget() { kept.clear(); }

const Group& Of(const std::wstring& id) {
    const auto found = kept.find(id);
    if (found != kept.end()) return found->second;
    Group group;
    const std::wstring file = File();
    const auto texts = rust::Parted(otb_group_read(file.data(), file.size(), id.data(), id.size()));
    for (size_t i = 0; i < texts.size(); ++i) {
        if (i == 0) group.name = texts[0];
        else group.apps.push_back(AppFrom(texts[i]));
    }
    if (IsFolder(id)) {
        for (const auto& app : group.apps) {
            const auto& p = app.pin;
            group.preview.children.push_back({p.key, p.name, p.appId, p.target, p.executable, {}});
            if (group.preview.children.size() == 4) break;
        }
    }
    return kept[id] = std::move(group);
}

std::wstring Save(const std::wstring& id, const std::vector<App>& apps) {
    std::vector<std::wstring> rows;
    for (const App& app : apps)
        rows.push_back(app.pin.name + kField + app.pin.appId + kField + app.pin.target + kField + app.pin.executable + kField + app.program);
    const std::wstring file = File(), all = rust::Joined(rows);
    const std::wstring made = rust::Take(otb_group_save(file.data(), file.size(), id.data(), id.size(), all.data(), all.size(), rust::Lang()));
    kept.clear();
    Log("groups", made.empty() ? "not kept" : "kept " + std::to_string(apps.size()) + " apps");
    return made;
}

std::wstring AddShortcut(const std::wstring& id, const Pin& pin, const Pin* second) {
    const auto encode = [](const Pin& p) {
        return p.name + kField + p.appId + kField + p.target + kField + p.executable + kField;
    };
    if (PlaceOf(pin) != Place::None || (second && PlaceOf(*second) != Place::None)) return {};
    auto row = encode(pin);
    if (second) row += L'\0' + encode(*second);
    const auto file = File();
    auto made = rust::Take(otb_folder_add_app(file.data(), file.size(), id.data(), id.size(), row.data(), row.size(), rust::Lang()));
    if (!made.empty()) kept.erase(made);
    return made;
}

std::wstring ImportFolder(const StartTile& tile) {
    if (tile.children.empty() || tile.children.size() > 24) return {};
    std::wstring rows;
    for (const auto& child : tile.children) {
        if (child.Folder() || child.Identity().empty()) return {};
        if (!rows.empty()) rows += L'\0';
        rows += child.name + kField + child.appId + kField + child.target + kField + child.executable + kField;
    }
    const auto file = File();
    auto id = rust::Take(otb_folder_add_app(file.data(), file.size(), L"", 0, rows.data(), rows.size(), rust::Lang()));
    if (!id.empty()) {
        kept.erase(id);
        if (!tile.name.empty()) Rename(id, tile.name);
    }
    return id;
}

bool Rename(const std::wstring& id, const std::wstring& name) { return Change(id, 0, 0, name); }
bool TakeOut(const std::wstring& id, size_t app) { return Change(id, 1, app, L""); }
bool Remove(const std::wstring& id) { return Change(id, 2, 0, L""); }

int Open(const std::wstring& id) {
    const std::wstring file = File();
    const auto start = rust::Parted(otb_group_open(file.data(), file.size(), id.data(), id.size()));
    for (const auto& row : start) {
        const App app = AppFrom(row);
        LaunchApp(app.pin.appId, app.pin.target.empty() ? app.pin.executable : app.pin.target);
    }
    Log("groups", "opened, " + std::to_string(start.size()) + " apps started");
    return int(start.size());
}

Pin PinOf(const std::wstring& id) {
    Pin pin = PlacePin(id, Place::Group);
    pin.name = Of(id).name;
    return pin;
}

}  // namespace otb::groups
