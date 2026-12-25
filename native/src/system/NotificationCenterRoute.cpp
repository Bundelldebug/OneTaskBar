#include "system/NotificationCenterRoute.h"

#include <objbase.h>
#include <uiautomation.h>

#include <cwctype>
#include <mutex>
#include <vector>

#include "core/Com.h"
#include "core/Log.h"
#include "shell/Takeover.h"
#include "ui/Draw.h"

namespace otb::notification_center {
namespace {

std::wstring Bare(const std::wstring& text) {
    std::wstring result;
    for (wchar_t c : text)
        if (!std::iswspace(c)) result += c;
    return result;
}

std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(std::towlower(c));
    return text;
}

// The shell's notification centre: a CoreWindow titled so, owned by ShellExperienceHost or ShellHost.
bool Center(HWND window) {
    if (!window || !IsWindow(window)) return false;
    wchar_t name[128]{};
    GetClassNameW(window, name, 128);
    if (std::wstring(name) != L"Windows.UI.Core.CoreWindow") return false;
    GetWindowTextW(window, name, 128);
    std::wstring title = name;
    if (title != L"알림 센터" && title != L"알림센터" && title != L"Notification Center") return false;
    DWORD id = 0;
    GetWindowThreadProcessId(window, &id);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!process) return false;
    wchar_t path[MAX_PATH]{};
    DWORD size = MAX_PATH;
    bool named = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
    CloseHandle(process);
    std::wstring file = Lower(path);
    return named && (file.find(L"\\shellexperiencehost.exe") != std::wstring::npos || file.find(L"\\shellhost.exe") != std::wstring::npos);
}

HWND FindCenter() {
    HWND front = GetAncestor(GetForegroundWindow(), GA_ROOT);
    if (Center(front)) return front;
    HWND window = nullptr;
    for (int i = 0; i < 80; ++i) {
        window = FindWindowExW(nullptr, window, L"Windows.UI.Core.CoreWindow", nullptr);
        if (!window) break;
        if (Center(window)) return window;
    }
    return nullptr;
}

std::wstring Name(IUIAutomationElement* element) {
    BSTR text = nullptr;
    if (FAILED(element->get_CurrentName(&text)) || !text) return L"";
    std::wstring result = text;
    SysFreeString(text);
    return result;
}

std::vector<Com<IUIAutomationElement>> Find(IUIAutomation* automation, IUIAutomationElement* root, PROPERTYID property, const VARIANT& value) {
    std::vector<Com<IUIAutomationElement>> found;
    Com<IUIAutomationCondition> condition;
    Com<IUIAutomationElementArray> all;
    if (FAILED(automation->CreatePropertyCondition(property, value, condition.Put())) ||
        FAILED(root->FindAll(TreeScope_Descendants, condition.Get(), all.Put())) || !all)
        return found;
    int count = 0;
    all->get_Length(&count);
    for (int i = 0; i < count; ++i) {
        Com<IUIAutomationElement> element;
        if (SUCCEEDED(all->GetElement(i, element.Put())) && element) found.push_back(element);
    }
    return found;
}

// The Name of the first descendant with this automation id.
std::wstring Words(IUIAutomation* automation, IUIAutomationElement* root, const wchar_t* id) {
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_BSTR;
    value.bstrVal = SysAllocString(id);
    auto found = Find(automation, root, UIA_AutomationIdPropertyId, value);
    VariantClear(&value);
    return found.empty() ? L"" : Name(found.front().Get());
}

// An app's notifications may be folded into a group: unfold this app's group so its entries exist.
void Unfold(IUIAutomation* automation, IUIAutomationElement* root, const std::wstring& app) {
    VARIANT yes;
    VariantInit(&yes);
    yes.vt = VT_BOOL;
    yes.boolVal = VARIANT_TRUE;
    for (auto& group : Find(automation, root, UIA_IsExpandCollapsePatternAvailablePropertyId, yes)) {
        std::wstring name = Name(group.Get());
        if (name != app + L"의 알림" && name != app + L" notifications" && name != L"Notifications from " + app) continue;
        Com<IUIAutomationExpandCollapsePattern> pattern;
        ExpandCollapseState state = ExpandCollapseState_LeafNode;
        if (SUCCEEDED(group->GetCurrentPatternAs(UIA_ExpandCollapsePatternId, __uuidof(IUIAutomationExpandCollapsePattern), pattern.PutVoid())) &&
            pattern && SUCCEEDED(pattern->get_CurrentExpandCollapseState(&state)) && state == ExpandCollapseState_Collapsed)
            pattern->Expand();
    }
}

std::wstring ShortTime(INT64 created) {
    FILETIME utc{DWORD(created), DWORD(created >> 32)}, local{};
    SYSTEMTIME time{};
    wchar_t text[64]{};
    if (!FileTimeToLocalFileTime(&utc, &local) || !FileTimeToSystemTime(&local, &time) ||
        !GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &time, nullptr, text, 64))
        return L"";
    return text;
}

std::vector<Com<IUIAutomationElement>> Matches(IUIAutomation* automation, IUIAutomationElement* root, const Entry& entry) {
    Unfold(automation, root, entry.app);
    VARIANT item;
    VariantInit(&item);
    item.vt = VT_I4;
    item.lVal = UIA_ListItemControlTypeId;
    Com<IUIAutomationTreeWalker> walker;
    automation->get_ControlViewWalker(walker.Put());
    std::vector<Com<IUIAutomationElement>> found;
    for (auto& element : Find(automation, root, UIA_ControlTypePropertyId, item)) {
        std::wstring label = Name(element.Get());
        if (!entry.title.empty() && Lower(label).find(Lower(entry.title)) == std::wstring::npos && label.find(L'…') == std::wstring::npos &&
            label.find(L"...") == std::wstring::npos)
            continue;
        Com<IUIAutomationVirtualizedItemPattern> virtualized;
        if (SUCCEEDED(element->GetCurrentPatternAs(UIA_VirtualizedItemPatternId, __uuidof(IUIAutomationVirtualizedItemPattern), virtualized.PutVoid())) &&
            virtualized)
            virtualized->Realize();
        std::wstring title = Words(automation, element.Get(), L"Title"), body = Words(automation, element.Get(), L"Content");
        if (body.empty()) body = Words(automation, element.Get(), L"MessageText");
        if (Bare(title) != Bare(entry.title) || Bare(body) != Bare(entry.body)) continue;
        Com<IUIAutomationElement> group;
        if (walker) walker->GetParentElement(element.Get(), group.Put());
        if (!entry.app.empty() && (!group || Lower(Name(group.Get())).find(Lower(entry.app)) == std::wstring::npos)) continue;
        found.push_back(element);
    }
    // The same words twice: today's entry with this time.
    if (found.size() > 1) {
        std::wstring time = ShortTime(entry.created);
        std::vector<Com<IUIAutomationElement>> timed;
        for (auto& element : found)
            if (Words(automation, element.Get(), L"TimeStamp") == time) timed.push_back(element);
        if (timed.size() == 1) return timed;
    }
    return found;
}

}  // namespace

static void OpenNotificationRoot(auto& entry, bool& press, auto& automation, HWND& known, HWND& center, bool& opened,
    bool& invoked, auto& mask, ULONGLONG& began, bool& again) {
    if (!center) center = FindCenter();
    // Not up after a while: the key may have closed one that was open behind; press it once more.
    if (opened && !again && GetTickCount64() - began > 700 && GetAncestor(GetForegroundWindow(), GA_ROOT) != center) {
        again = true;
        shell::WindowsKey('N');
    }
    if (center && IsWindowVisible(center)) {
        known = center;
        mask();
        Com<IUIAutomationElement> root;
        if (SUCCEEDED(automation->ElementFromHandle(center, root.Put())) && root) {
            auto matches = Matches(automation.Get(), root.Get(), entry);
            if (matches.size() == 1 && !press) {
                invoked = true;
            } else if (matches.size() == 1) {
                Com<IUIAutomationInvokePattern> invoke;
                if (SUCCEEDED(matches.front()->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern), invoke.PutVoid())) && invoke) {
                    AllowSetForegroundWindow(ASFW_ANY);
                    invoked = SUCCEEDED(invoke->Invoke());
                }
            }
        }
    }
    if (!invoked) Sleep(45);
}

bool Open(const Entry& entry, bool press) {
    static std::mutex gate;
    std::lock_guard<std::mutex> lock(gate);
    Com<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), automation.PutVoid()))) return false;
    // The shell keeps one centre window: remembering it lets it be masked before it shows again.
    static HWND known = nullptr;
    HWND center = FindCenter();
    if (!center && Center(known)) center = known;
    bool already = center && IsWindowVisible(center) && GetAncestor(GetForegroundWindow(), GA_ROOT) == center;
    bool opened = false, invoked = false;
    HWND masked = nullptr;
    auto mask = [&] {
        if (already || !center || masked == center) return;
        takeover::Hide(center);
        masked = center;
    };
    if (!already) {
        mask();
        shell::WindowsKey('N');
        opened = true;
    }
    ULONGLONG began = GetTickCount64();
    bool again = false;
    for (int i = 0; i < 40 && !invoked && GetTickCount64() - began < 2500; ++i) {
        OpenNotificationRoot(entry, press, automation, known, center, opened, invoked, mask, began, again);
    }
    // Pressed, or only looked up: close what was opened here. A missing or ambiguous entry that was to be pressed stays
    // for the user in the Windows centre.
    if (opened && (invoked || !press)) {
        Sleep(120);
        if (center && GetAncestor(GetForegroundWindow(), GA_ROOT) == center) shell::WindowsKey('N');
        Sleep(250);  // its closing animation stays unseen
    }
    if (masked) takeover::UnmaskWindow(masked);
    Log("notification", invoked ? (press ? "pressed in the Windows centre" : "found in the Windows centre") : "not found in the Windows centre");
    return opened || already;
}

void Recover() {
    HWND window = nullptr;
    for (int i = 0; i < 80; ++i) {
        window = FindWindowExW(nullptr, window, L"Windows.UI.Core.CoreWindow", nullptr);
        if (!window) break;
        if (Center(window)) takeover::UnmaskWindow(window);
    }
}

}  // namespace otb::notification_center
