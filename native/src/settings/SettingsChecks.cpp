#include "settings/SettingsChecks.h"
#include "settings/SettingsModel.h"

#include <algorithm>
#include <fstream>
#include <filesystem>
#include <map>
#include <thread>

#include "core/Log.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "system/SoftwareUpdate.h"

namespace otb::settings {
namespace {
const char* KindName(Kind kind) {
    static const char* names[] = {"heading", "note", "toggle", "choice", "chips", "glow", "buttons", "slider", "combo",
                                  "desktop-style", "expander", "input", "power", "info", "charge", "wallpaper"};
    return names[int(kind)];
}
bool Has(const std::wstring& text, const wchar_t* word) { return text.find(word) != std::wstring::npos; }
Json Number(int value) { return Json::Of(double(value)); }

bool CheckStore(Json& cases) {
    const std::wstring name = L"native-store-fixture-" + std::to_wstring(GetCurrentProcessId()) + L".json";
    const std::wstring path = LegacyDataFolder() + L"\\" + name;
    auto value = [](int number) {
        Json result = Json::Object();
        result.Set("revision", Number(number));
        return result;
    };
    bool passed = true;
    auto record = [&](const wchar_t* title, bool ok) {
        Json test = Json::Object();
        test.Set("name", Json::Of(std::wstring(title)));
        test.Set("passed", Json::Of(ok));
        cases.Push(std::move(test));
        passed = passed && ok;
    };
    if (!data::Save(name, value(1)))
        return false;
    HANDLE reader = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool replaced = reader != INVALID_HANDLE_VALUE && data::Save(name, value(2));
    char old[128]{};
    DWORD count = 0;
    bool snapshot = reader != INVALID_HANDLE_VALUE && ReadFile(reader, old, sizeof(old), &count, nullptr);
    if (reader != INVALID_HANDLE_VALUE)
        CloseHandle(reader);
    record(L"An open reader keeps its old snapshot while the next complete revision is installed",
           replaced && snapshot && Json::Parse(std::string(old, count))["revision"].Number() == 1 &&
           Json::ReadFile(path)["revision"].Number() == 2);

    HANDLE brief = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (brief == INVALID_HANDLE_VALUE) {
        record(L"A short sharing lock is retried", false);
    } else {
        std::thread release([brief] {
            Sleep(20);
            CloseHandle(brief);
        });
        bool saved = data::Save(name, value(3));
        release.join();
        record(L"A short sharing lock is retried", saved && Json::ReadFile(path)["revision"].Number() == 3);
    }
    HANDLE locked = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool refused = locked != INVALID_HANDLE_VALUE && !data::Save(name, value(4));
    if (locked != INVALID_HANDLE_VALUE)
        CloseHandle(locked);
    record(L"A persistent lock reports failure and preserves the previous complete revision",
           refused && Json::ReadFile(path)["revision"].Number() == 3);
    DeleteFileW(path.c_str());
    return passed;
}
}

bool CheckRows() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
        Log("rows-test", "refused: isolated data folder required");
        return false;
    }
    Json original;
    if (!data::Load(L"settings.json", original))
        return false;
    Json storeCases = Json::Array();
    bool storagePassed = CheckStore(storeCases);
    Prefs prefs;
    prefs.Load();
    Host host;
    std::map<std::string, bool> states;
    std::vector<std::string> writes, actions;
    host.state = [&](const std::string& key) { return states[key]; };
    host.changed = [&](const std::string& key) { writes.push_back(key); };
    host.action = [&](const std::string& key, int value) {
        actions.push_back(key);
        states[key] = value != 0;
        return std::wstring();
    };
    Context context;
    context.prefs = &prefs;
    context.host = &host;
    context.status = [](const std::wstring&) {};
    context.refresh = [] {};
    context.window = [] { return HWND(nullptr); };
    auto sections = BuildSections(context);
    Json rows = Json::Array();
    int checked = 0, failed = 0, deferred = 0;
    std::function<void(const std::wstring&, bool, std::vector<Block>&)> walk;
    walk = [&](const std::wstring& section, bool sectionShown, std::vector<Block>& blocks) {
        for (auto& block : blocks) {
            walk(section, sectionShown, block.children);
            if (!block.set && !block.submit)
                continue;
            Json row = Json::Object();
            row.Set("section", Json::Of(section));
            row.Set("sectionVisible", Json::Of(sectionShown));
            row.Set("title", Json::Of(block.title));
            row.Set("kind", Json::Of(Widen(KindName(block.kind))));
            row.Set("visible", Json::Of(!block.visible || block.visible()));
            row.Set("enabled", Json::Of(!block.enabled || block.enabled()));
            Json cases = Json::Array();
            std::vector<int> values;
            std::wstring reason;
            bool routed = Has(block.title, L"작업표시줄 대체") || Has(block.title, L"자동 숨기기") ||
                          Has(block.title, L"관리자 권한") || Has(block.title, L"우클릭 메뉴");
            if (Has(block.title, L"자동 시작"))
                reason = L"Login task: separate system-state validation required";
            else if (block.kind == Kind::Toggle || block.kind == Kind::Choice)
                values = {0, 1};
            else if (block.kind == Kind::Chips || block.kind == Kind::Combo) {
                for (int i = 0; i < int(block.options.size()); ++i) {
                    const auto& label = block.options[size_t(i)];
                    if (Has(label, L"사용자") || Has(label, L"직접") || Has(label, L"선택")) {
                        ++deferred;
                        continue;
                    }
                    values.push_back(i);
                }
            } else if (block.kind == Kind::Slider)
                values = {block.low, block.low + ((block.high - block.low) / (2 * std::max(1, block.step))) * block.step, block.high};
            else if (block.kind == Kind::Power)
                values = {0, 1, 9999};
            else if (block.kind == Kind::DesktopStyle)
                values = {1, 2, 3};
            else
                reason = L"Action/input/picker: functional probe or owner verification required";
            for (int value : values) {
                if (!data::Save(L"settings.json", original)) {
                    ++failed;
                    break;
                }
                prefs.Load();
                states.clear();
                writes.clear();
                actions.clear();
                int before = block.get ? block.get() : -1;
                block.set(value);
                int after = block.get ? block.get() : -1;
                ++checked;
                bool passed = routed ? !actions.empty() : after == value;
                Json test = Json::Object();
                test.Set("set", Number(value));
                test.Set("before", Number(before));
                test.Set("after", Number(after));
                test.Set("passed", Json::Of(passed));
                test.Set("scope", Json::Of(std::wstring(routed ? L"dispatch-only" : L"preference-round-trip")));
                Json keys = Json::Array();
                for (const auto& key : writes)
                    keys.Push(Json::Of(Widen(key)));
                for (const auto& key : actions)
                    keys.Push(Json::Of(L"action:" + Widen(key)));
                test.Set("keys", std::move(keys));
                cases.Push(std::move(test));
                if (!passed) {
                    ++failed;
                    Log("rows-test", "FAIL " + Narrow(section + L" / " + block.title) + " set " + std::to_string(value) + " read " + std::to_string(after));
                }
            }
            if (!reason.empty() || routed) {
                ++deferred;
                row.Set("runtime", Json::Of(reason.empty() ? std::wstring(L"System action dispatched to inert host; system behaviour not exercised") : reason));
            }
            row.Set("cases", std::move(cases));
            rows.Push(std::move(row));
        }
    };
    for (auto& section : sections)
        walk(section.name, !section.visible || section.visible(), section.blocks);
    bool restored = data::Save(L"settings.json", original);
    prefs.Load();
    Json result = Json::Object();
    result.Set("scope", Json::Of(std::wstring(L"settings model only; not whole-product certification")));
    result.Set("version", Json::Of(update::Detail()));
    result.Set("beta", Json::Of(update::Beta()));
    result.Set("fluidAvailable", Json::Of(update::FluidAvailable()));
    result.Set("savedUiVersion", Number(prefs.Int("UIVersion", 85)));
    result.Set("effectiveUiVersion", Number(style::Version()));
    result.Set("checked", Number(checked));
    result.Set("failed", Number(failed));
    result.Set("runtimeCasesOutstanding", Number(deferred));
    result.Set("restored", Json::Of(restored));
    result.Set("storagePassed", Json::Of(storagePassed));
    result.Set("storageCases", std::move(storeCases));
    result.Set("rows", std::move(rows));
    std::ofstream(std::filesystem::path(DataFolder()) / L"settings-rows.json", std::ios::binary) << result.Serialize();
    Log("rows-test", "checked " + std::to_string(checked) + ", failed " + std::to_string(failed) + ", runtime cases outstanding " + std::to_string(deferred));
    return failed == 0 && restored && storagePassed;
}
}
