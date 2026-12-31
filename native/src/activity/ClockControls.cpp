#include "activity/ClockControls.h"

#include <appmodel.h>
#include <objbase.h>
#include <uiautomation.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <map>
#include <filesystem>
#include <fstream>
#include <shellapi.h>

#include "core/Com.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/AppWindows.h"

namespace otb::clock_controls {
namespace {
bool ClockProcess(DWORD process) {
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return false;
    wchar_t family[256]{};
    UINT32 length = ARRAYSIZE(family);
    const bool clock = GetPackageFamilyName(handle, &length, family) == ERROR_SUCCESS &&
                       _wcsicmp(family, L"Microsoft.WindowsAlarms_8wekyb3d8bbwe") == 0;
    CloseHandle(handle);
    return clock;
}
std::wstring Property(IUIAutomationElement* element, bool id) {
    BSTR value = nullptr;
    const HRESULT result = id ? element->get_CurrentAutomationId(&value) : element->get_CurrentName(&value);
    std::wstring text;
    if (SUCCEEDED(result) && value) text = value;
    if (value) SysFreeString(value);
    return text;
}
std::wstring RuntimeKey(IUIAutomationElement* element) {
    SAFEARRAY* id = nullptr;
    std::wstring key;
    if (SUCCEEDED(element->GetRuntimeId(&id)) && id) {
        LONG first = 0, last = -1;
        if (SafeArrayGetDim(id) == 1 && SUCCEEDED(SafeArrayGetLBound(id, 1, &first)) && SUCCEEDED(SafeArrayGetUBound(id, 1, &last)) && last - first < 64) {
            for (LONG i = first; i <= last; ++i) {
                int value = 0;
                if (SUCCEEDED(SafeArrayGetElement(id, &i, &value))) key += std::to_wstring(value) + L".";
            }
        }
        SafeArrayDestroy(id);
    }
    return key;
}
struct Tree {
    std::vector<Control> controls;
    std::vector<Com<IUIAutomationElement>> elements;
};
}  // namespace

bool Owns(HWND window) {
    if (!window) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (ClockProcess(process)) return true;
    wchar_t type[80]{};
    GetClassNameW(window, type, ARRAYSIZE(type));
    if (wcscmp(type, L"ApplicationFrameWindow") != 0) return false;
    bool found = false;
    EnumChildWindows(window, [](HWND child, LPARAM data) -> BOOL {
        DWORD process = 0;
        GetWindowThreadProcessId(child, &process);
        if (!ClockProcess(process)) return TRUE;
        *reinterpret_cast<bool*>(data) = true;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

static Tree ReadClockElements(auto& tree, const ULONGLONG& deadline, auto& controls, auto& automation, auto& all) {
    Com<IUIAutomationTreeWalker> walker;
    automation->get_ControlViewWalker(walker.Put());
    int count = 0;
    all->get_Length(&count);
    if (count > 1024) return tree;
    for (int i = 0; i < count; ++i) {
        if (GetTickCount64() >= deadline) return Tree{};
        Com<IUIAutomationElement> element;
        if (FAILED(all->GetElement(i, element.Put())) || !element) continue;
        Control item;
        element->get_CurrentControlType(&item.type);
        BOOL enabled = FALSE;
        element->get_CurrentIsEnabled(&enabled);
        item.enabled = enabled != FALSE;
        item.id = Property(element.Get(), true);
        if (item.id == L"TimerViewGrid") item.group = RuntimeKey(element.Get());
        item.name = Property(element.Get(), false);
        auto parent = element;
        for (int depth = 0; walker && depth < 6; ++depth) {
            if (GetTickCount64() >= deadline) return Tree{};
            Com<IUIAutomationElement> next;
            if (FAILED(walker->GetParentElement(parent.Get(), next.Put())) || !next) break;
            const auto id = Property(next.Get(), true);
            if (item.group.empty() && id == L"TimerViewGrid") item.group = RuntimeKey(next.Get());
            item.context += L"/" + id + L":" + Property(next.Get(), false);
            parent = std::move(next);
        }
        controls.push_back(std::move(item));
        tree.elements.push_back(std::move(element));
    }
    return tree;
}

static Tree Read(HWND window) {
    Tree tree;
    const ULONGLONG deadline = GetTickCount64() + 3000;
    auto& controls = tree.controls;
    Com<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), automation.PutVoid()))) return tree;
    Com<IUIAutomation2> bounded;
    if (SUCCEEDED(automation->QueryInterface(__uuidof(IUIAutomation2), bounded.PutVoid()))) {
        bounded->put_ConnectionTimeout(1000);
        bounded->put_TransactionTimeout(1000);
    }
    Com<IUIAutomationElement> root;
    Com<IUIAutomationCondition> condition;
    Com<IUIAutomationElementArray> all;
    if (FAILED(automation->ElementFromHandle(window, root.Put())) || !root ||
        FAILED(automation->CreateTrueCondition(condition.Put())) ||
        FAILED(root->FindAll(TreeScope_Descendants, condition.Get(), all.Put())) || !all) return tree;
    return ReadClockElements(tree, deadline, controls, automation, all);
}

std::vector<Control> Inspect(HWND window) { return Read(window).controls; }

HWND Window() {
    HWND best = nullptr;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        if (WindowTitle(window).empty() || !Owns(window)) return TRUE;
        auto& best = *reinterpret_cast<HWND*>(data);
        if (!best || IsWindowVisible(window)) best = window;
        return !IsWindowVisible(window);
    }, reinterpret_cast<LPARAM>(&best));
    return best;
}

int Pick(const std::vector<Control>& controls, const Target& target, Action action) {
    const std::wstring button = target.stopwatch ?
        (action == Action::Reset ? L"StopwatchResetButton" : action == Action::Lap ? L"StopwatchLapButton" : L"StopwatchPlayPauseButton") :
        (action == Action::Reset ? L"TimerResetButton" : L"TimerPlayPauseButton");
    if (!target.stopwatch && action == Action::Lap) return -1;
    std::vector<int> candidates;
    for (size_t i = 0; i < controls.size(); ++i) {
        const auto& item = controls[i];
        if (item.id == button && item.enabled && item.type == UIA_ButtonControlTypeId) candidates.push_back(int(i));
    }
    if (target.stopwatch) return candidates.size() == 1 ? candidates.front() : -1;
    std::vector<int> matched;
    for (int i : candidates) {
        const auto& item = controls[i];
        bool match = !target.id.empty() && item.context.find(target.id) != std::wstring::npos;
        for (const auto& text : controls) {
            if (text.group != item.group || item.group.empty()) continue;
            if (text.id == L"TimerNameText" && !target.label.empty() && text.name == target.label) match = true;
        }
        if (match) matched.push_back(i);
    }
    if (matched.size() == 1) return matched.front();
    // Never guess which timer the user meant when names repeat or more than one timer is exposed.
    return matched.empty() && candidates.size() == 1 && target.label.empty() && target.id.empty() ? candidates.front() : -1;
}

static bool InvokeClockControl(HWND& window, auto& target, auto& action, HANDLE& stop, auto& tree, int& selected) {
    const std::wstring page = target.stopwatch ? L"StopwatchButton" : L"TimerButton";
    for (size_t i = 0; i < tree.controls.size(); ++i) {
        if (tree.controls[i].id != page || !tree.controls[i].enabled) continue;
        auto choice = tree.elements[i].template As<IUIAutomationSelectionItemPattern>();
        if (!choice) tree.elements[i]->GetCurrentPatternAs(UIA_SelectionItemPatternId, __uuidof(IUIAutomationSelectionItemPattern), choice.PutVoid());
        if (!choice || FAILED(choice->Select())) return true;
        for (int retry = 0; retry < 12; ++retry) {
            if (stop && WaitForSingleObject(stop, 60) == WAIT_OBJECT_0) return true;
            if (!stop) Sleep(60);
            tree = Read(window);
            selected = Pick(tree.controls, target, action);
            if (selected >= 0) break;
        }
        break;
    }
    return false;
}

bool Invoke(HWND window, const Target& target, Action action, HANDLE stop, bool fixture) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    const bool isolated = GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) != 0;
    if (fixture ? process != GetCurrentProcessId() : isolated) return false;
    if (!fixture && !Owns(window)) return false;
    if (stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0) return false;
    auto tree = Read(window);
    if (fixture) {
        for (auto& control : tree.controls) {
            if (control.id == L"1501") control.id = L"TimerPlayPauseButton";
            if (control.id == L"1502") control.id = L"TimerResetButton";
        }
    }
    int selected = Pick(tree.controls, target, action);
    if (selected < 0 && !fixture) {
        if (InvokeClockControl(window, target, action, stop, tree, selected)) return false;
    }
    if (selected < 0 || (stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)) return false;
    // The accessible name can include an announcement before the final action ("paused, Start").
    auto name = tree.controls[selected].name;
    const auto comma = name.rfind(L',');
    if (comma != std::wstring::npos) name.erase(0, comma + 1);
    std::transform(name.begin(), name.end(), name.begin(), towlower);
    const bool starts = name.find(L"시작") != std::wstring::npos || name.find(L"계속") != std::wstring::npos ||
                        name.find(L"start") != std::wstring::npos || name.find(L"resume") != std::wstring::npos ||
                        name.find(L"開始") != std::wstring::npos || name.find(L"再開") != std::wstring::npos ||
                        name.find(L"开始") != std::wstring::npos || name.find(L"继续") != std::wstring::npos;
    const bool pauses = name.find(L"일시") != std::wstring::npos || name.find(L"pause") != std::wstring::npos ||
                        name.find(L"一時停止") != std::wstring::npos || name.find(L"暂停") != std::wstring::npos;
    if ((action == Action::Pause && starts) || (action == Action::Resume && pauses)) return true;
    if ((action == Action::Pause || action == Action::Resume) && !starts && !pauses) return false;
    Com<IUIAutomationInvokePattern> invoke;
    tree.elements[selected]->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern), invoke.PutVoid());
    return invoke && SUCCEEDED(invoke->Invoke());
}

bool InspectReal() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    std::vector<HWND> windows;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        if (Owns(window)) reinterpret_cast<std::vector<HWND>*>(data)->push_back(window);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&windows));
    Json rows = Json::Array();
    for (HWND window : windows) {
        for (const auto& control : Inspect(window)) {
            Json row = Json::Object();
            row.Set("id", Json::Of(control.id));
            row.Set("name", Json::Of(control.name));
            row.Set("context", Json::Of(control.context));
            row.Set("group", Json::Of(control.group));
            row.Set("type", Json::Of(double(control.type)));
            row.Set("enabled", Json::Of(control.enabled));
            rows.Push(std::move(row));
        }
    }
    Json report = Json::Object();
    report.Set("windows", Json::Of(double(windows.size())));
    report.Set("controls", std::move(rows));
    report.Set("scope", Json::Of(std::wstring(L"Read-only existing Clock UIA metadata; no invocation, keys, mouse, clock data writes or source activation")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"clock-controls-real.json", std::ios::binary) << report.Serialize();
    return true;
}
}  // namespace otb::clock_controls
