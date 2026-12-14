#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace otb {

// C# NativeOsdGate: Windows' own volume / brightness bar (Explorer's hosts in window band 18) is kept fully
// transparent while this app shows its own, so no native frame is painted first; a SHOW of it that `replace` answers
// with its own bar is also hidden. What was changed is written to a lease file, so it comes back on exit, after a crash
// (the guard process) or with --restore.
class OsdGate {
public:
    // `replace`: this app shows its own bar for what just changed; true when it does.
    explicit OsdGate(std::function<bool()> replace);
    ~OsdGate();
    OsdGate(const OsdGate&) = delete;
    OsdGate& operator=(const OsdGate&) = delete;

    // Masks the hosts that exist now (new ones are caught by their events).
    void Refresh();
    // Gives back what a process that no longer runs had masked.
    static void Recover();

private:
    struct Record {
        HWND window = nullptr;
        DWORD pid = 0, flags = 0;
        LONG_PTR style = 0;
        COLORREF color = 0;
        BYTE alpha = 255;
    };
    static void CALLBACK Event(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    static bool Restore(const Record& record);
    void Acquire(HWND window);
    void Save() const;

    std::function<bool()> replace;
    std::vector<Record> records;
    HWINEVENTHOOK hook = nullptr;
    static OsdGate* instance;
};

}  // namespace otb
