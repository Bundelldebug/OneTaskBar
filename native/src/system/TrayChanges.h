#pragma once
#include <windows.h>

#include <algorithm>
#include <vector>

namespace otb::tray_detail {
// The pin reader owns one worker thread. Out-of-context WinEvents are delivered only
// on that thread when it pumps, never to a COM sink during provider teardown.
class Changes {
public:
    Changes() = default;
    Changes(const Changes&) = delete;
    Changes& operator=(const Changes&) = delete;
    ~Changes() { Watch(nullptr); }

    void Watch(HWND next) {
        if (next == root)
            return;
        active = nullptr;
        if (structure)
            UnhookWinEvent(structure);
        if (properties)
            UnhookWinEvent(properties);
        structure = properties = nullptr;
        renamed.clear();
        checking.clear();
        root = next;
        dirty = false;
        if (!root)
            return;
        DWORD process = 0;
        const DWORD thread = GetWindowThreadProcessId(root, &process);
        if (!thread || !process)
            return;
        active = this;
        structure = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_REORDER, nullptr, Changed,
                                    process, thread, WINEVENT_OUTOFCONTEXT);
        properties = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_NAMECHANGE, nullptr, Changed,
                                     process, thread, WINEVENT_OUTOFCONTEXT);
    }

    // True when something changed that a pin may show. `concernsPin(window, object, child)` is asked about each renamed
    // element: Windows' clock renames itself every second when it shows seconds, and that alone is no reason to read the
    // whole taskbar again.
    template <typename ConcernsPin>
    bool Poll(ConcernsPin concernsPin, bool scanDue) {
        MSG message{};
        for (int n = 0; n < 16 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++n)
            DispatchMessageW(&message);
        // COM calls can deliver more events. Process a stable batch and leave new
        // names for the next poll. A full scan already covers this batch.
        checking.swap(renamed);
        for (const auto& element : checking) {
            if (dirty || scanDue) break;
            if (concernsPin(element.window, element.object, element.child)) dirty = true;
        }
        checking.clear();
        const bool result = dirty || scanDue;
        dirty = false;
        return result;
    }

    ULONGLONG FallbackMs() const { return structure && properties ? 15000 : 3000; }

private:
    struct Renamed {
        HWND window;
        LONG object, child;
    };
    HWND root = nullptr;
    HWINEVENTHOOK structure = nullptr, properties = nullptr;
    bool dirty = false;
    std::vector<Renamed> renamed, checking;
    inline static thread_local Changes* active = nullptr;

    static void CALLBACK Changed(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
        auto* self = active;
        if (!self || self->dirty || !window || (hook != self->structure && hook != self->properties))
            return;
        if (window != self->root && !IsChild(self->root, window))
            return;
        if (event != EVENT_OBJECT_NAMECHANGE || self->renamed.size() >= 64) {
            self->dirty = true;
            return;
        }
        const auto same = [&](const Renamed& entry) {
            return entry.window == window && entry.object == object && entry.child == child;
        };
        if (std::none_of(self->renamed.begin(), self->renamed.end(), same))
            self->renamed.push_back({window, object, child});
    }
};
}
