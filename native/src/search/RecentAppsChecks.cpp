#include "search/RecentApps.h"
#include "shell/DataStore.h"
#include "core/Log.h"
#include "launcher/SearchPanel.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include <dwmapi.h>

#include <filesystem>
#include <fstream>
#include <limits>

namespace otb::recent {
bool Check() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
        return false;
    }
    Json original;
    if (!data::Load(L"recent-apps.json", original)) {
        return false;
    }
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    const double base = 621355968000000000.0;
    std::vector<CatalogApp> catalog;
    check(L"Empty history stores only in isolated data", data::Save(L"recent-apps.json", Json::Array()));
    check(L"No fixed or alphabetic filler on first use", Recommend(catalog, 12).empty());
    for (int i = 0; i < 15; ++i) {
        const auto key = L"fixture.app." + std::to_wstring(i);
        catalog.push_back({key, key, key});
        Record(key, base + i * 10000000.0);
    }
    auto list = Recommend(catalog, 20);
    check(L"Most recent twelve, not first twelve catalog entries", list.size() == 12 && list.front()->appId == L"fixture.app.14" && list.back()->appId == L"fixture.app.3");
    check(L"Zero requested recommendations is empty", Recommend(catalog, 0).empty());
    check(L"Repeat launch recorded with case-insensitive identity", Record(L"FIXTURE.APP.1", base + 200000000.0));
    catalog.push_back(catalog[1]);
    list = Recommend(catalog, 12);
    size_t duplicates = 0;
    for (const auto* app : list) {
        if (app->appId == L"fixture.app.1") {
            ++duplicates;
        }
    }
    check(L"Relaunch moves to front without duplicate cards", list.size() == 12 && list.front()->appId == L"fixture.app.1" && duplicates == 1);
    Json saved;
    data::Load(L"recent-apps.json", saved);
    const auto before = saved.Serialize();
    check(L"Invalid timestamps and empty key rejected", !Record(L"", base) && !Record(L"bad", -1) && !Record(L"bad", std::numeric_limits<double>::quiet_NaN()));
    data::Load(L"recent-apps.json", saved);
    check(L"Rejected input leaves stored history intact", saved.Serialize() == before);

    AppWindow running;
    running.appId = L"fixture.app.5";
    running.started = ULONGLONG(base - 504911232000000000.0 + 300000000.0);
    Prepare(catalog, {running});
    list = Recommend(catalog, 12);
    check(L"Observed external process start updates the order", !list.empty() && list.front()->appId == running.appId);
    check(L"Explicit native launch updates immediately", Record(L"fixture.app.2"));
    list = Recommend(catalog, 12);
    check(L"Wall-clock launch supersedes older process start", !list.empty() && list.front()->appId == L"fixture.app.2");
    Prepare(catalog, {running});
    check(L"Reobserving old process cannot overwrite newer launch", Recommend(catalog, 12).front()->appId == L"fixture.app.2");

    const auto inert = std::filesystem::path(DataFolder()) / L"recent-fixture.exe";
    std::ofstream(inert, std::ios::binary) << "Inert data fixture; never executed.";
    AppWindow standalone;
    standalone.executable = inert.wstring();
    standalone.started = running.started + 10000000;
    Prepare(catalog, {standalone});
    bool direct = false;
    for (const auto& app : catalog) {
        if (app.appId == standalone.executable) {
            direct = app.launchTarget == standalone.executable && app.Source() == standalone.executable;
        }
    }
    check(L"Standalone running app retains direct launch and icon source", direct);
    std::vector<CatalogApp> reopened;
    Prepare(reopened, {});
    auto afterClose = Recommend(reopened, 12);
    check(L"Closed standalone app remains available from observed history", afterClose.size() == 1 && afterClose.front()->appId == standalone.executable);
    Json originalCache;
    data::Load(L"startup-dock-cache.json", originalCache);
    Json cached = Json::Object(), pins = Json::Array(), pin = Json::Object();
    pin.Set("AppID", Json::Of(std::wstring(L"registered.fixture")));
    pin.Set("Executable", Json::Of(standalone.executable));
    pins.Push(pin);
    cached.Set("Pins", pins);
    data::Save(L"startup-dock-cache.json", cached);
    std::vector<CatalogApp> registered{{L"Registered fixture", L"registered.fixture", L"fixture"}};
    Record(L"registered.fixture", base + 500000000);
    Prepare(registered, {standalone});
    auto aliases = Recommend(registered, 12);
    check(L"Registered ID and exact executable alias produce one card", registered.size() == 1 && aliases.size() == 1 && aliases.front()->appId == L"registered.fixture");
    check(L"Copied resolved pin cache restored", data::Save(L"startup-dock-cache.json", originalCache));
    std::filesystem::remove(inert);

    data::Save(L"recent-apps.json", Json::Array());
    for (int i = 0; i < 80; ++i) {
        Record(L"bounded." + std::to_wstring(i), base + i * 10000000.0);
    }
    data::Load(L"recent-apps.json", saved);
    check(L"History is bounded to newest64 entries", saved.Items().size() == 64 && saved.Items().front()["Key"].String() == L"bounded.79" && saved.Items().back()["Key"].String() == L"bounded.16");
    Json wrong = Json::Object();
    wrong.Set("UnknownSchema", Json::Of(true));
    data::Save(L"recent-apps.json", wrong);
    check(L"Unexpected schema is not overwritten", !Record(L"refuse", base) && Json::ReadFile(LegacyDataFolder() + L"\\recent-apps.json").Serialize() == wrong.Serialize());
    data::Save(L"recent-apps.json", original);
    check(L"Real search scene contains exactly the current top12", SearchPanel::CheckRecentUI());
    check(L"Original copied history restored", data::Save(L"recent-apps.json", original));
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Actual isolated MRU file, repeated launches, external start metadata, standalone source and bounds; no application executed")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"recent-apps-checks.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb::recent

namespace otb {
bool SearchPanel::CheckRecentUI() {
    LauncherPanel::KeepOnDeactivate(true);
    SearchPanel panel;
    panel.OpenWith(L"");
    const auto begin = GetTickCount64();
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (FrameClock::Instance().Active()) {
            FrameClock::Instance().Tick();
            DwmFlush();
        } else {
            Sleep(10);
        }
    } while (GetTickCount64() - begin < 1200 || (FrameClock::Instance().Running(&panel) && GetTickCount64() - begin < 6000));
    DwmFlush();
    auto expected = RecommendApps(panel.catalog, 12);
    size_t drawn = 0;
    for (const auto& item : panel.items) {
        if (item.kind == kApp) {
            ++drawn;
        }
    }
    const bool passed = panel.query.empty() && panel.apps.size() <= 12 && panel.apps == expected && drawn == panel.apps.size() &&
                        !FrameClock::Instance().Running(&panel) && SaveProbeWindow(panel.Handle(), DataFolder() + L"\\recent-search.png");
    panel.HideNow();
    LauncherPanel::KeepOnDeactivate(false);
    return passed;
}
}  // namespace otb
