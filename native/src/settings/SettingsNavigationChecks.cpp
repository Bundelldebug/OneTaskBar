#include "settings/SettingsWindow.h"
#include "ui/FluidLook.h"
#include "settings/SettingsLayout.h"
#include "shell/DataStore.h"
#include "ui/Loc.h"
#include "ui/AccessChecks.h"
#include "PanelProbe.h"
#include "core/Log.h"
#include "ui/Style.h"
#include "gfx/FrameClock.h"

#include <algorithm>

namespace otb {
using namespace settings;
using namespace settings::layout;

void SettingsWindow::CheckSearchReturn(auto& record, auto& click, int layout) {
    search.SetText(L"시계 초 표시");
    Search();
    const int oldPage = page;
    const bool searchStayed = oldPage == layout;
    if (!settingMatches.empty()) click({&kEntryKey, 1000});
    record(L"Search results retain context until chosen, and then restore the root navigation",
           searchStayed && page != oldPage && query.empty() && matching.size() == 7);
}

void SettingsWindow::CheckVersionPreview(auto& record, auto& click, auto& find) {
    Search();
    ProbePage(SectionIndex(L"UI 버전"), 0);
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
    record(L"Borderless fullscreen option is indexed", std::any_of(settingIndex.begin(), settingIndex.end(), [](const auto& hit) {
        return hit.block && hit.block->title == L"테두리 없는 전체화면에서 작업표시줄 숨기기";
    }));
    const int layout = SectionIndex(L"화면 구성");
    const int top = SectionIndex(L"상단바와 아일랜드");
    const int widgetsTop = SectionIndex(L"상단 상태 표시줄 위젯");
    const int local = SectionIndex(L"일정 · 할 일 · 시스템");
    ProbePage(layout, 0);
    const bool root = matching.size() == 7 && click({&kDestinationKey, top + 1}) && page == top;
    const bool next = root && click({&kDestinationKey, widgetsTop + 1}) && page == widgetsTop;
    const bool deep = next && click({&kDestinationKey, local + 1}) && page == local;
    record(L"Three nested destinations open from the root without a second sidebar", deep &&
           RootOf(local) == layout && PathFor(local, false).find(L"상단 상태 표시줄 위젯") != std::wstring::npos);
    const bool returned = deep && click({&kBackKey, 1}) && page == widgetsTop;
    SendMessageW(Handle(), WM_KEYDOWN, VK_ESCAPE, 0);
    const bool escape = returned && page == top;
    SendMessageW(Handle(), WM_SYSKEYDOWN, VK_LEFT, 1L << 29);
    record(L"Back button, Escape and Alt+Left each return one level", escape && page == layout);
    CheckSearchReturn(record, click, layout);
}

Json SettingsWindow::CheckRemovedService(auto& checks, auto& original, auto& record, auto& click, auto& find,
    const int& launcher) {
    search.SetText(L"외부 서비스");
    Search();
    record(L"Removed service setup is not indexed", matching.empty() && settingMatches.empty());
    search.SetText(L"");
    Search();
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
    const bool phoneResult = !matching.empty() && matching.front() == launcher && query == L"phone";
    record(L"F3 and actual own-window text input find phone settings", shortcut && phoneResult);
    if (phoneResult) click({&kEntryKey, launcher + 1});
    record(L"Selecting the result opens its actual page", phoneResult && page == launcher && query.empty());
    Focus(nullptr);
    search.SetText(L"");
    Search();
    record(L"Searching and browsing preserve all saved preferences",
           Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize());
    ProbePage(0, 0);
    return checks;
}

bool SettingsWindow::FindControlBounds(auto& key) {
    // The real page deliberately withholds input while an outgoing sheet is visible.
    // Wait only for the finite transition; a missing target after it settles is a failure.
    const auto until = GetTickCount64() + 1200;
    while ((previous >= 0 || (style::Fluid() && style::Animations() && view.arrival < fluid_look::kArriveSeconds)) &&
           GetTickCount64() < until && FrameClock::Instance().Active()) {
        Sleep(8);
        FrameClock::Instance().Tick();
    }
    auto found = std::find_if(spots.begin(), spots.end(), [key](const Spot& spot) { return spot.key == key; });
    if (found == spots.end())
        return false;
    D2D1_RECT_F box = found->rect;
    LPARAM point = MAKELPARAM(int((box.left + box.right) * .5f * surface.Scale()), int((box.top + box.bottom) * .5f * surface.Scale()));
    SendMessageW(Handle(), WM_LBUTTONDOWN, MK_LBUTTON, point);
    SendMessageW(Handle(), WM_LBUTTONUP, 0, point);
    Render();
    return true;
}

void SettingsWindow::CheckListedPage(auto& record, auto& click) {
    // A single setting: found by its own words, listed under its page, and a press shows it lit.
    search.SetText(L"시계 초 표시");
    Search();
    const int taskbar = SectionIndex(L"수치와 실행 표시");
    bool listed = !settingMatches.empty() && settingIndex[size_t(settingMatches.front())].section == taskbar;
    const Block* wanted = listed ? settingIndex[size_t(settingMatches.front())].block : nullptr;
    bool shown = listed && click({&kEntryKey, 1000}) && page == taskbar && view.flash == wanted && view.locate == wanted;
    Render();
    bool placed = shown && view.locatedTop > 0;
    record(L"A single setting is listed and opens on its page, lit", shown && placed);
}

void SettingsWindow::PumpNavigation() {
    const auto deadline = GetTickCount64() + 400;
    while (opening < .2 && GetTickCount64() < deadline) {
        Sleep(10);
        FrameClock::Instance().Tick();
    }
}

void SettingsWindow::HandleFluidPointer() {
    // The pointer probes below run synchronously; pump the opening frames that a real user sees
    // before Fluid allows pointer input.
    if (style::Fluid() && style::Animations()) {
        PumpNavigation();
    }
}

void SettingsWindow::CheckMultiwordSearch(auto& record, auto& click, auto& find, const int& widgets) {
    record(L"Multiple words find weather controls", find(L"weather location", widgets));
    {
        CheckListedPage(record, click);
    }
    search.SetText(L"no-result-987654321");
    Search();
    record(L"An empty result has no stale category target", matching.empty() &&
           std::none_of(spots.begin(), spots.end(), [](const Spot& spot) { return spot.key.first == &kEntryKey; }));
    search.SetText(L"");
}

// Tab and the keys on a page longer than the window, and what a screen reader hears of it.
void SettingsWindow::CheckKeys(auto& fixture, auto& record) {
    SettingsWindow& window = fixture;
    const auto pump = [&](int milliseconds) {
        const auto until = GetTickCount64() + ULONGLONG(milliseconds);
        while (GetTickCount64() < until) {
            for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
            Sleep(4);
        }
    };
    const auto switches = [&](int each) {
        const auto& blocks = window.sections[size_t(each)].blocks;
        return !window.SectionShown(each) ? 0 : std::count_if(blocks.begin(), blocks.end(), [](const Block& block) { return block.kind == Kind::Toggle && (!block.visible || block.visible()); });
    };
    int index = 0;
    for (int each = 1; each < int(window.sections.size()); ++each)
        if (switches(each) > switches(index)) index = each;
    window.ProbePage(index, 0);
    pump(1500);
    std::vector<const Block*> wanted, reached;
    for (const Block& block : window.sections[size_t(index)].blocks)
        if (block.kind == Kind::Toggle && (!block.visible || block.visible())) wanted.push_back(&block);
    window.ForgetKeyed();
    bool seen = true;
    for (int i = 0; i < 160; ++i) {
        window.StepKeyed(1);
        reached.push_back(static_cast<const Block*>(window.keyed.first));
        const auto stops = window.Stops();
        seen = seen && std::any_of(stops.begin(), stops.end(), [&](const Spot* spot) { return spot->key == window.keyed; });
    }
    const auto missed = std::count_if(wanted.begin(), wanted.end(), [&](const Block* block) { return std::find(reached.begin(), reached.end(), block) == reached.end(); });
    for (const Block* block : wanted)
        if (std::find(reached.begin(), reached.end(), block) == reached.end()) Log("settings-keys", "not reached: " + Narrow(block->title));
    record(L"Tab reaches every switch of a long page", !wanted.empty() && missed == 0);
    record(L"and what it is on is always in view", seen);
    if (wanted.empty()) return;
    for (int i = 0; i < 160 && window.keyed.first != wanted.back(); ++i) window.StepKeyed(1);
    const Block* last = wanted.back();
    const int before = last->get();
    SendMessageW(window.Handle(), WM_KEYDOWN, VK_SPACE, 0);
    const bool turned = last->get() != before;
    SendMessageW(window.Handle(), WM_KEYDOWN, VK_SPACE, 0);
    record(L"Space turns it and turns it back", turned && last->get() == before);
    pump(500);
    SaveProbeWindow(window.Handle(), DataFolder() + L"\\settings-keyboard.png");
    const auto heard = access::Listen(window.Handle(), L"", pump);
    record(L"A screen reader hears the settings by name",
           heard.parts.size() > 12 && std::none_of(heard.parts.begin(), heard.parts.end(), [](const auto& part) { return part.first.empty(); }));
    record(L"and which one the keyboard is on", heard.focus);
    window.ForgetKeyed();
    window.Render();
}

Json SettingsWindow::ProbeNavigation() {
    Json checks = Json::Array();
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return checks;
    HandleFluidPointer();
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    auto record = [&](const wchar_t* name, bool passed) {
        Json check = Json::Object();
        check.Set("name", Json::Of(std::wstring(name)));
        check.Set("passed", Json::Of(passed));
        checks.Push(std::move(check));
    };
    auto click = [&](Key key) {
        return FindControlBounds(key);
    };
    auto find = [&](const std::wstring& text, int expected) {
        search.SetText(text);
        Search();
        bool found = !matching.empty() && matching.front() == expected;
        return found && click({&kEntryKey, expected + 1}) && page == expected;
    };
    Json korean = original;
    korean.Set("Language", Json::Of(std::wstring(L"ko")));
    data::Save(L"settings.json", korean);
    loc::Reload(korean);
    RebuildSearchIndex();
    const int launcher = SectionIndex(L"시작과 검색"), media = SectionIndex(L"미디어와 전체화면"),
              widgets = SectionIndex(L"바탕화면 위젯");
    record(L"Phone keyword opens the Start controls", find(L"phone", launcher));
    record(L"Korean initials open Start and search", find(L"ㅅㅈㄱㄱㅅ", launcher));
    record(L"Media alias ranks the media page first", find(L"미디어", media));
    record(L"Words typed with the English layout find Korean media", find(L"aleldj", media));
    CheckMultiwordSearch(record, click, find, widgets);
    CheckVersionPreview(record, click, find);
    CheckKeys(*this, record);
    // Turning a switch there and back writes a value that may not have been in the file.
    data::Save(L"settings.json", original);
    loc::Reload(original);
    return CheckRemovedService(checks, original, record, click, find, launcher);
}
}  // namespace otb
