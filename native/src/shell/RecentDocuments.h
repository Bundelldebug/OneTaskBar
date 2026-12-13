#pragma once
#include "shell/StartData.h"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace otb {
// One outstanding shell read. The window receives a signal only, never an owning pointer.
class RecentDocuments {
public:
    ~RecentDocuments();
    void Refresh(HWND window, UINT message);
    bool Take(std::vector<RecentItem>& items);
    bool Loading() const { return loading; }

private:
    void Run();
    bool loading = false; // UI thread only
    std::mutex gate;
    std::condition_variable wake;
    std::thread worker;
    HWND target = nullptr;
    UINT signal = 0;
    bool stop = false, requested = false, ready = false;
    std::vector<RecentItem> result;
};
}
