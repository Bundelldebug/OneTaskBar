#include "shell/RecentDocuments.h"
#include <objbase.h>
#include <system_error>

namespace otb {
RecentDocuments::~RecentDocuments() {
    {
        std::lock_guard lock(gate);
        stop = true;
        wake.notify_one();
    }
    if (worker.joinable())
        worker.join();
}

void RecentDocuments::Refresh(HWND window, UINT message) {
    std::lock_guard lock(gate);
    target = window;
    signal = message;
    ready = false;
    requested = loading = true;
    if (!worker.joinable()) {
        try {
            worker = std::thread(&RecentDocuments::Run, this);
        } catch (const std::system_error&) {
            requested = loading = false;
            return;
        }
    }
    wake.notify_one();
}

bool RecentDocuments::Take(std::vector<RecentItem>& items) {
    std::lock_guard lock(gate);
    if (!ready)
        return false;
    items = std::move(result);
    ready = loading = false;
    return true;
}

void RecentDocuments::Run() {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        std::unique_lock lock(gate);
        wake.wait(lock, [&] { return stop || requested; });
        if (stop)
            break;
        requested = false;
        lock.unlock();
        auto next = SUCCEEDED(init) ? ReadRecentItems(24) : std::vector<RecentItem>{};
        lock.lock();
        // If Start reopened during the scan, discard this snapshot and service only the latest request.
        if (stop || requested)
            continue;
        result = std::move(next);
        ready = true;
        PostMessageW(target, signal, 0, 0);
    }
    if (SUCCEEDED(init))
        CoUninitialize();
}
}
