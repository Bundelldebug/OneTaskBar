#include "settings/SettingsWindow.h"
#include "settings/SettingsLayout.h"
#include "shell/DataStore.h"
#include "ui/Loc.h"
#include "ui/Style.h"
#include "gfx/FrameClock.h"

#include <algorithm>

namespace otb {
using namespace settings;
using namespace settings::layout;

Json SettingsWindow::ProbeNavigation() {
    Json checks = Json::Array();
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return checks;
    // The pointer probes below run synchronously; pump the opening frames that a real user sees
    // before Fluid allows pointer input.
    if (style::Fluid() && style::Animations()) {
        const auto deadline = GetTickCount64() + 400;
        while (opening < .2 && GetTickCount64() < deadline) {
            Sleep(10);
            FrameClock::Instance().Tick();
        }
    }
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    auto record = [&](const wchar_t* name, bool passed) {
        Json check = Json::Object();
        check.Set("name", Json::Of(std::wstring(name)));
        check.Set("passed", Json::Of(passed));
        checks.Push(std::move(check));
    };
    auto click = [&](Key key) {
        auto found = std::find_if(spots.begin(), spots.end(), [key](const Spot& spot) { return spot.key == key; });
        if (found == spots.end())
            return false;
        D2D1_RECT_F box = found->rect;
        LPARAM point = MAKELPARAM(int((box.left + box.right) * .5f * surface.Scale()), int((box.top + box.bottom) * .5f * surface.Scale()));
        SendMessageW(Handle(), WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendMessageW(Handle(), WM_LBUTTONUP, 0, point);
        Render();
        return true;
    };
    auto find = [&](const std::wstring& text, int expected) {
        search.SetText(text);
        Search();
        bool found = !matching.empty() && matching.front() == expected && page == expected;
        return found && click({&kEntryKey, expected + 1}) && page == expected;
    };
    Json korean = original;
    korean.Set("Language", Json::Of(std::wstring(L"ko")));
    loc::Reload(korean);
    RebuildSearchIndex();
    const int launcher = SectionIndex(L"시작과 검색"), media = SectionIndex(L"미디어와 전체화면"),
              widgets = SectionIndex(L"바탕화면 위젯");
    record(L"Phone keyword opens the Start controls", find(L"phone", launcher));
    record(L"Korean initials open Start and search", find(L"ㅅㅈㄱㄱㅅ", launcher));
    record(L"Media alias ranks the media page first", find(L"미디어", media));
    record(L"Words typed with the English layout find Korean media", find(L"aleldj", media));
    record(L"Multiple words find weather controls", find(L"weather location", widgets));
    {
        // A single setting: found by its own words, listed under its page, and a press shows it lit.
        search.SetText(L"시계 초 표시");
        Search();
        const int taskbar = SectionIndex(L"작업표시줄");
        bool listed = !settingMatches.empty() && settingIndex[size_t(settingMatches.front())].section == taskbar;
        const Block* wanted = listed ? settingIndex[size_t(settingMatches.front())].block : nullptr;
        bool shown = listed && click({&kEntryKey, 1000}) && page == taskbar && view.flash == wanted && view.locate == wanted;
        Render();
        bool placed = shown && view.locatedTop > 0;
        record(L"A single setting is listed and opens on its page, lit", shown && placed);
    }
    search.SetText(L"no-result-987654321");
    Search();
    record(L"An empty result has no stale category target", matching.empty() &&
           std::none_of(spots.begin(), spots.end(), [](const Spot& spot) { return spot.key.first == &kEntryKey; }));
    search.SetText(L"");
    Search();
    ProbePage(0, 0);
    versionPreview = false;
    listScroll = Tween{};
    Render();
    bool preview = click({&kPreviewKey, 1}) && versionPreview && click({&kPreviewKey, 1}) && !versionPreview;
    record(L"Version preview expands and folds without changing the UI version", preview);
    bool categories = true;
    for (int index = 0; index < int(sections.size()); ++index) {
        if (!SectionShown(index))
            continue;
        categories = find(sections[size_t(index)].name, index) && categories;
    }
    record(L"Every visible category can be found and opened", categories);
    for (const wchar_t* language : {L"en", L"ja", L"zh"}) {
        Json translated = original;
        translated.Set("Language", Json::Of(std::wstring(language)));
        loc::Reload(translated);
        RebuildSearchIndex();
        std::wstring title = loc::T(sections[size_t(launcher)].name);
        record((std::wstring(L"Localized category search: ") + language).c_str(), find(title, launcher));
    }
    style::Reload();
    RebuildSearchIndex();
    search.SetText(L"");
    Search();
    Focus(nullptr);
    SendMessageW(Handle(), WM_KEYDOWN, VK_F3, 0);
    bool shortcut = focused == &search;
    for (wchar_t letter : std::wstring(L"phone"))
        SendMessageW(Handle(), WM_CHAR, letter, 0);
    record(L"F3 and actual own-window text input open phone settings", shortcut && page == launcher && query == L"phone");
    Focus(nullptr);
    search.SetText(L"");
    Search();
    record(L"Searching and browsing preserve all saved preferences",
           Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize());
    ProbePage(0, 0);
    return checks;
}
}  // namespace otb
