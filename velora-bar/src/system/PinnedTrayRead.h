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
std::wstring Identity(IUIAutomationElement* element);
std::wstring Label(IUIAutomationElement* element);
std::optional<std::vector<Entry>> Read(IUIAutomation* automation, HWND window, bool fixture);
bool Activate(IUIAutomation* automation, Entry& entry, HWND root, bool context, bool fixture);
}
