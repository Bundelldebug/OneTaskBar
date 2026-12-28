#include <optional>
#include "system/PinnedTrayRead.h"
#include <algorithm>
#include <cstdlib>
#include <oleacc.h>
#include <sstream>

namespace otb::pinned_detail {
std::wstring Text(BSTR value) {
    std::wstring text = value ? value : L"";
    SysFreeString(value);
    return text;
}
std::wstring Label(IUIAutomationElement* element) {
    BSTR value = nullptr;
    return SUCCEEDED(element->get_CurrentName(&value)) ? Text(value) : L"";
}
std::wstring Identity(IUIAutomationElement* element) {
    SAFEARRAY* runtime = nullptr;
    if (FAILED(element->GetRuntimeId(&runtime)) || !runtime)
        return {};
    std::wostringstream key;
    LONG begin = 0, end = -1;
    SafeArrayGetLBound(runtime, 1, &begin);
    SafeArrayGetUBound(runtime, 1, &end);
    for (LONG i = begin; i <= end; ++i) {
        int value = 0;
        SafeArrayGetElement(runtime, &i, &value);
        key << value << L':';
    }
    SafeArrayDestroy(runtime);
    return key.str();
}
bool Peer(const std::wstring& id, const std::wstring& type, bool classic) {
    // XAML's system buttons (clock, network, volume, input and overflow) have their own native controls.
    // Application pins use NotifyIcon, including icons with an empty tooltip.
    if (id == L"SystemTrayIcon")
        return type.find(L"NotifyIcon") != std::wstring::npos;
    return classic && type == L"ToolbarWindow32" && id.find(L"Chevron") == std::wstring::npos;
}
bool ConcernsPin(const std::vector<RECT>& systemButtons, HWND window, LONG object, LONG child) {
    if (systemButtons.empty()) return true;
    Com<IAccessible> accessible;
    VARIANT self;
    VariantInit(&self);
    if (FAILED(AccessibleObjectFromEvent(window, object, child, accessible.Put(), &self)) || !accessible) {
        VariantClear(&self);
        return true;
    }
    LONG left = 0, top = 0, width = 0, height = 0;
    const HRESULT located = accessible->accLocation(&left, &top, &width, &height, self);
    VariantClear(&self);
    if (FAILED(located) || width <= 0 || height <= 0)
        return true;
    const auto sameEdge = [](LONG a, LONG b) { return std::abs(a - b) <= 1; };
    return std::none_of(systemButtons.begin(), systemButtons.end(), [&](const RECT& button) {
        return sameEdge(button.left, left) && sameEdge(button.top, top) && sameEdge(button.right, left + width) && sameEdge(button.bottom, top + height);
    });
}

static bool ReadElementBounds(bool& fixture, auto& result, auto& all, BOOL& rootAway, RECT& rootBox, HWND& classic,
    RECT& classicBox, int& index, std::vector<RECT>* systemButtons) {
    Com<IUIAutomationElement> element;
    if (FAILED(all->GetElement(index, element.Put())) || !element)
        return true;
    BSTR value = nullptr;
    element->get_CachedAutomationId(&value);
    std::wstring id = Text(value);
    value = nullptr;
    element->get_CachedClassName(&value);
    std::wstring name = Text(value);
    BOOL away = FALSE;
    RECT box{};
    element->get_CachedIsOffscreen(&away);
    element->get_CachedBoundingRectangle(&box);
    if (systemButtons && id == L"SystemTrayIcon" && !name.empty() && !Peer(id, name, false))
        systemButtons->push_back(box);
    RECT inside{};
    bool oldTray = classic && IntersectRect(&inside, &classicBox, &box) && EqualRect(&inside, &box);
    if ((!fixture && !Peer(id, name, oldTray)) || (!rootAway && away) ||
        box.right <= box.left || box.bottom <= box.top ||
        !IntersectRect(&inside, &rootBox, &box) || !EqualRect(&inside, &box))
        return true;
    value = nullptr;
    element->get_CachedName(&value);
    Entry entry;
    entry.item.name = Text(value);
    std::wstring runtime = Identity(element.Get());
    if (runtime.empty())
        return true;
    entry.item.key = runtime + L"|" + entry.item.name;
    entry.element = std::move(element);
    entry.bounds = box;
    result.push_back(std::move(entry));
    return false;
}

std::optional<std::vector<Entry>> Query::Read(IUIAutomation* automation, HWND window, bool fixture, std::vector<RECT>* systemButtons) {
    std::vector<Entry> result;
    Com<IUIAutomationElement> root;
    Com<IUIAutomationElementArray> all;
    if (!window) return std::nullopt;
    if (!buttons || !properties || !rootProperties) {
        VARIANT type{};
        type.vt = VT_I4;
        type.lVal = UIA_ButtonControlTypeId;
        Com<IUIAutomationCacheRequest> cache;
        if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, type, buttons.Put())) || !buttons ||
            FAILED(automation->CreateCacheRequest(rootProperties.Put())) || !rootProperties ||
            FAILED(rootProperties->AddProperty(UIA_IsOffscreenPropertyId)) ||
            FAILED(automation->CreateCacheRequest(cache.Put())) || !cache)
            return std::nullopt;
        for (int property : {UIA_NamePropertyId, UIA_AutomationIdPropertyId, UIA_ClassNamePropertyId,
                             UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId}) {
            if (FAILED(cache->AddProperty(property))) return std::nullopt;
        }
        properties = std::move(cache);
    }
    if (FAILED(automation->ElementFromHandleBuildCache(window, rootProperties.Get(), root.Put())) || !root ||
        FAILED(root->FindAllBuildCache(TreeScope_Descendants, buttons.Get(), properties.Get(), all.Put())) || !all)
        return std::nullopt;
    BOOL rootAway = FALSE;
    if (FAILED(root->get_CachedIsOffscreen(&rootAway))) root->get_CurrentIsOffscreen(&rootAway);
    RECT rootBox{};
    if (!GetWindowRect(window, &rootBox))
        return std::nullopt;
    HWND classic = fixture ? window : FindWindowExW(window, nullptr, L"TrayNotifyWnd", nullptr);
    RECT classicBox{};
    if (classic)
        GetWindowRect(classic, &classicBox);
    int count = 0;
    if (FAILED(all->get_Length(&count)))
        return std::nullopt;
    for (int i = 0; i < std::min(count, 512); ++i) {
        if (ReadElementBounds(fixture, result, all, rootAway, rootBox, classic, classicBox, i, systemButtons)) continue;
    }
    bool vertical = rootBox.bottom - rootBox.top > rootBox.right - rootBox.left;
    std::stable_sort(result.begin(), result.end(), [vertical](const Entry& a, const Entry& b) {
        return vertical ? a.bounds.top < b.bounds.top : a.bounds.left < b.bounds.left;
    });
    return result;
}
static bool ResolveTrayParent(auto& automation, HWND& root) {
    Com<IUIAutomationElement> parent;
    BOOL parentAway = FALSE;
    // A hidden child is stale. A whole taskbar parked off-screen by auto-hide still owns its pins.
    if (FAILED(automation->ElementFromHandle(root, parent.Put())) || !parent ||
        FAILED(parent->get_CurrentIsOffscreen(&parentAway)) || !parentAway)
        return true;
    return false;
}

static bool InvokeTrayMenu(auto& entry, HWND& root, bool& fixture, RECT& box, HWND& child) {
    // Own classic buttons use an owned message; XAML peers use their accessibility menu action.
    if (!fixture) {
        auto menu = entry.element.template As<IUIAutomationElement3>();
        if (menu && SUCCEEDED(menu->ShowContextMenu()))
            return true;
    }
    if (child && child != root && IsChild(root, child)) {
        return PostMessageW(child, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(child),
                            MAKELPARAM((box.left + box.right) / 2, (box.top + box.bottom) / 2)) != FALSE;
    }
    return false;
}

bool Activate(IUIAutomation* automation, Entry& entry, HWND root, bool context, bool fixture) {
    if (!IsWindow(root) || Identity(entry.element.Get()) + L"|" + Label(entry.element.Get()) != entry.item.key)
        return false;
    BOOL enabled = FALSE, away = FALSE;
    if (FAILED(entry.element->get_CurrentIsEnabled(&enabled)) || !enabled ||
        FAILED(entry.element->get_CurrentIsOffscreen(&away)))
        return false;
    RECT box{}, rootBox{}, inside{};
    if (FAILED(entry.element->get_CurrentBoundingRectangle(&box)) || !GetWindowRect(root, &rootBox) ||
        !IntersectRect(&inside, &rootBox, &box) || !EqualRect(&inside, &box))
        return false;
    if (away) {
        if (ResolveTrayParent(automation, root)) return false;
    }
    UIA_HWND native = nullptr;
    entry.element->get_CurrentNativeWindowHandle(&native);
    HWND child = reinterpret_cast<HWND>(native);
    if (fixture) {
        DWORD process = 0;
        GetWindowThreadProcessId(child, &process);
        if (!child || process != GetCurrentProcessId() || !IsChild(root, child))
            return false;
    }
    if (context) {
        return InvokeTrayMenu(entry, root, fixture, box, child);
    }
    Com<IUIAutomationInvokePattern> invoke;
    if (SUCCEEDED(entry.element->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern), invoke.PutVoid())) && invoke)
        return SUCCEEDED(invoke->Invoke());
    Com<IUIAutomationLegacyIAccessiblePattern> legacy;
    return SUCCEEDED(entry.element->GetCurrentPatternAs(UIA_LegacyIAccessiblePatternId, __uuidof(IUIAutomationLegacyIAccessiblePattern), legacy.PutVoid())) &&
           legacy && SUCCEEDED(legacy->DoDefaultAction());
}
}
