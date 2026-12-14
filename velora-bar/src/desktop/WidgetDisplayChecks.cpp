#include "desktop/DesktopWidgets.h"
#include "desktop/WidgetDisplay.h"
#include "core/Log.h"
#include "settings/SettingsModel.h"
#include "shell/DataStore.h"

#include <filesystem>
#include <fstream>

namespace otb {

void DesktopWidgets::RecordDisplayFixture(auto& record, auto& b, auto& a) {
    auto slot = [](const std::wstring& id, const std::wstring& monitor) {
        Json row = Json::Object();
        row.Set("Id", Json::Of(id));
        row.Set("Monitor", Json::Of(monitor));
        row.Set("Key", Json::Of(std::wstring(L"calendar:2x2")));
        row.Set("Color", Json::Of(std::wstring(L"orange")));
        row.Set("Open", Json::Of(std::wstring(L"none")));
        row.Set("FutureField", Json::Of(37.0));
        return row;
    };
    Json other = slot(L"other", b.id), offline = slot(L"offline", L"id:unplugged");
    Json fixture = Json::Array();
    fixture.Push(slot(L"primary", L""));
    fixture.Push(slot(L"legacy", a.device));
    fixture.Push(other);
    fixture.Push(offline);
    record(L"Fixture writes only to isolated data", data::Save(L"desktop-widgets.json", fixture));
    record(L"Selected monitor default layout saved", WriteDefault(0));
    Json changed;
    data::Load(L"desktop-widgets.json", changed);
    bool keptOther = false, keptOffline = false, replaced = true;
    for (const auto& row : changed.Items()) {
        if (row["Id"].String() == L"other") {
            keptOther = row.Serialize() == other.Serialize();
        }
        if (row["Id"].String() == L"offline") {
            keptOffline = row.Serialize() == offline.Serialize();
        }
        replaced = replaced && row["Id"].String() != L"primary" && row["Id"].String() != L"legacy";
    }
    record(L"Reset preserves other and unplugged rows byte for byte", keptOther && keptOffline && replaced && changed.Items().size() > 4);
    const std::string before = changed.Serialize();
    record(L"Disconnected reset refuses without changing layout", !ResetDefault(L"id:unplugged") && Json::ReadFile(LegacyDataFolder() + L"\\desktop-widgets.json").Serialize() == before);
}

bool DesktopWidgets::CheckMonitorSettings(auto& original, auto& places, bool& passed, auto& checks, auto& record, auto& b,
    auto& a, auto& prefs) {
    // Use real settings callbacks against a selected disconnected profile; never invoke desktop-menu/admin actions.
    prefs.Set("WidgetSettingsMonitor", Json::Of(b.id));
    data::Save(L"settings.json", prefs);
    settings::Prefs model;
    model.Load();
    settings::Host host;
    std::string notified;
    host.changed = [&](const std::string& key) { notified = key; };
    settings::Context context{&model, &host};
    context.status = [](const std::wstring&) {};
    context.refresh = [] {};
    auto pages = settings::BuildSections(context);
    bool callback = false, disabled = false;
    for (auto& page : pages) {
        for (auto& block : page.blocks) {
            if (block.title == L"이 디스플레이에 위젯 표시") {
                block.set(1);
                callback = block.get() == 1 && widgets::ReadDisplayStyle(model.Snapshot(), b.id).enabled && widgets::ReadDisplayStyle(model.Snapshot(), a.id).opacity == 100 && notified == "NativeWidgetDisplays";
            }
            if (block.kind == settings::Kind::Buttons && block.options.size() == 3 && block.options.front() == L"위젯 추가 및 배치 편집") {
                disabled = block.enabled && !block.enabled();
            }
        }
    }
    record(L"Settings callback edits only the selected profile", callback);
    record(L"Disconnected monitor layout actions are disabled", disabled);
    record(L"Copied owner files restored", data::Save(L"settings.json", original) && data::Save(L"desktop-widgets.json", places));
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Two synthetic display identities, actual persisted layout defaults and settings callbacks; no physical second-monitor transfer")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"widget-displays.json", std::ios::binary) << report.Serialize();
    return passed;
}

void DesktopWidgets::CheckDisplayStyles(auto& record, auto& a, auto& b, auto& prefs) {
    prefs.Set("WidgetGlass", Json::Of(false));
    prefs.Set("WidgetOpacity", Json::Of(65.0));
    prefs.Set("WidgetBlur", Json::Of(12.0));
    prefs.Set("Untouched", Json::Of(std::wstring(L"keep")));
    auto style = widgets::ReadDisplayStyle(prefs, a.id);
    record(L"Legacy global material inherited without migration", style.enabled && !style.glass && style.opacity == 65 && style.blur == 12 && !prefs.Has("NativeWidgetDisplays"));
    widgets::SetDisplayStyle(prefs, a.id, "Opacity", Json::Of(40.0));
    widgets::SetDisplayStyle(prefs, b.id, "Opacity", Json::Of(90.0));
    widgets::SetDisplayStyle(prefs, b.id, "Enabled", Json::Of(false));
    widgets::SetDisplayStyle(prefs, b.id, "Glass", Json::Of(true));
    auto first = widgets::ReadDisplayStyle(prefs, a.id), second = widgets::ReadDisplayStyle(prefs, b.id);
    record(L"Display materials and visibility remain independent", first.opacity == 40 && !first.glass && first.enabled && second.opacity == 90 && second.glass && !second.enabled);
    widgets::SetDisplayStyle(prefs, L"ID:FIXTURE-DISPLAY-A", "Blur", Json::Of(16.0));
    record(L"Identity case changes do not duplicate or erase profiles", prefs["NativeWidgetDisplays"].Items().size() == 2 && widgets::ReadDisplayStyle(prefs, a.id).blur == 16 && prefs["Untouched"].String() == L"keep");
    widgets::SetDisplayStyle(prefs, a.id, "Opacity", Json::Of(900.0));
    widgets::SetDisplayStyle(prefs, a.id, "Blur", Json::Of(-2.0));
    record(L"Malformed numeric profile values are bounded", widgets::ReadDisplayStyle(prefs, a.id).opacity == 100 && widgets::ReadDisplayStyle(prefs, a.id).blur == 0);
    widgets::SetDisplayStyle(prefs, a.device, "Opacity", Json::Of(25.0));
    record(L"Stable identity wins over a legacy device alias", widgets::ReadDisplayStyle(prefs, a.id, a.device).opacity == 100);
    record(L"Disconnected display is never remapped to the only screen", FindWidgetScreen({a}, b.id) == -1 && FindWidgetScreen({a}, L"") == 0 && FindWidgetScreen(screens, b.device) == 1);
}

bool DesktopWidgets::CheckDisplays() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
        return false;
    }
    Json original, places;
    if (!data::Load(L"settings.json", original) || !data::Load(L"desktop-widgets.json", places)) {
        return false;
    }
    bool passed = true;
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    WidgetScreen a, b;
    a.id = L"id:fixture-display-a";
    a.device = L"fixture-a";
    b.id = L"id:fixture-display-b";
    b.device = L"fixture-b";
    a.width = b.width = 1920;
    a.height = b.height = 1080;
    screens = {a, b};

    Json prefs = Json::Object();
    CheckDisplayStyles(record, a, b, prefs);

    RecordDisplayFixture(record, b, a);

    return CheckMonitorSettings(original, places, passed, checks, record, b, a, prefs);
}

}  // namespace otb
