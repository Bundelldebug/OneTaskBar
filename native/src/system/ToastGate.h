#pragma once
#include <windows.h>

#include <functional>
#include <vector>

namespace otb {

// C# NativeToastGate: Windows' own notification popup (the shell's "새 알림" CoreWindow) is kept fully transparent and
// click-through while this app shows its own popups; the notification history and centre stay Windows'. What was
// changed is written to a lease file, so it comes back on exit, after a crash (the guard process) or with --restore.
class ToastGate {
public:
    // `active`: this app is showing the popups (it can read notifications); otherwise Windows' popups are left alone.
    explicit ToastGate(std::function<bool()> active);
    ~ToastGate();
    ToastGate(const ToastGate&) = delete;
    ToastGate& operator=(const ToastGate&) = delete;

    // Masks the popup window that exists now, or gives it back when no longer active.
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
    void Release();
    void Save() const;

    std::function<bool()> active;
    std::vector<Record> records;
    HWINEVENTHOOK lifecycle = nullptr, names = nullptr;
    static ToastGate* instance;
};

}  // namespace otb
