#pragma once
#include <windows.h>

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
    bool Poll(ConcernsPin concernsPin) {
        renamed.clear();
        MSG message{};
        for (int n = 0; n < 16 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++n)
            DispatchMessageW(&message);
        for (const auto& element : renamed) {
            if (dirty)
                break;
            dirty = concernsPin(element.window, element.object, element.child);
        }
        const bool result = dirty;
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
    std::vector<Renamed> renamed;
    inline static thread_local Changes* active = nullptr;

    static void CALLBACK Changed(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
        auto* self = active;
        if (!self || self->dirty || !window || (hook != self->structure && hook != self->properties))
            return;
        if (window != self->root && !IsChild(self->root, window))
            return;
        if (event == EVENT_OBJECT_NAMECHANGE)
            self->renamed.push_back({window, object, child});
        else
            self->dirty = true;
    }
};
}
