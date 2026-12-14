#pragma once
#include <windows.h>
#include <atomic>
#include <string>
#include <thread>

namespace otb {
// Windows listener events do not consistently report data-only progress updates. Observe DB/WAL writes only while
// live notifications exist; ignore SHM traffic caused by readers. Blocks on events, never an idle polling timer.
class LiveNotificationWatch {
public:
    explicit LiveNotificationWatch(HWND target, std::wstring folder = {});
    ~LiveNotificationWatch();
    void SetActive(bool active);
private:
    void Run();
    HWND target;
    std::wstring folder;
    HANDLE stop = nullptr, wake = nullptr;
    std::atomic<bool> active{false};
    std::thread thread;

    void ConsumeNotificationEntry(HANDLE& directory, HANDLE& ready);
};
}  // namespace otb
