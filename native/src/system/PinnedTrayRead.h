#pragma once
#include <uiautomation.h>
#include <optional>
#include "core/Com.h"
#include "system/PinnedTray.h"

namespace otb::pinned_detail {
struct Entry {
    PinnedTrayItem item;
    Com<IUIAutomationElement> element;
    RECT bounds{};
    uint64_t hash = 0;
};
bool Peer(const std::wstring& id, const std::wstring& type, bool classic);
// False only for an element known to be one of Windows' own tray buttons (clock, network, volume), never a pin: it lies
// where the last read of the taskbar found such a button.
bool ConcernsPin(const std::vector<RECT>& systemButtons, HWND window, LONG object, LONG child);
std::wstring Identity(IUIAutomationElement* element);
std::wstring Label(IUIAutomationElement* element);
// Reuse only the query description on the worker. Each scan gets fresh elements.
struct Query {
    Com<IUIAutomationCondition> buttons;
    Com<IUIAutomationCacheRequest> properties;
    Com<IUIAutomationCacheRequest> rootProperties;
    std::optional<std::vector<Entry>> Read(IUIAutomation* automation, HWND window, bool fixture,
                                           std::vector<RECT>* systemButtons);
};
bool Activate(IUIAutomation* automation, Entry& entry, HWND root, bool context, bool fixture);
}
