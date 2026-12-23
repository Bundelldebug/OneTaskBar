#include "shell/WindowTable.h"

#include <objbase.h>

#include <algorithm>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "core/Log.h"

namespace otb::window_table {

namespace {

struct Entry {
    DWORD process = 0, thread = 0;
    ProcessFacts facts;
};

struct Table {
    std::mutex gate;
    std::map<HWND, Entry> known;
    List latest;

    std::mutex wakeGate;
    std::condition_variable wake;
    std::set<std::pair<HWND, UINT>> waiting;
    bool stopping = false;
    std::thread worker;
};

Table& Shared() {
    static Table* table = new Table;
    return *table;
}

bool Same(const std::vector<AppWindow>& a, const std::vector<AppWindow>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const AppWindow& x, const AppWindow& y) {
        return x.handle == y.handle && x.started == y.started && x.title == y.title && x.appId == y.appId && x.executable == y.executable;
    });
}

void Publish(std::vector<AppWindow> windows) {
    Table& table = Shared();
    std::lock_guard lock(table.gate);
    if (!table.latest || !Same(*table.latest, windows)) table.latest = std::make_shared<const std::vector<AppWindow>>(std::move(windows));
    std::erase_if(table.known, [](const auto& entry) { return !IsWindow(entry.first); });
}

void Work() {
    Table& table = Shared();
    const HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        std::set<std::pair<HWND, UINT>> asked;
        {
            std::unique_lock lock(table.wakeGate);
            table.wake.wait(lock, [&table] { return table.stopping || !table.waiting.empty(); });
            if (table.stopping) break;
            asked.swap(table.waiting);
        }
        Publish(ListAppWindows());
        for (const auto& [target, message] : asked) PostMessageW(target, message, 0, 0);
    }
    if (SUCCEEDED(ready)) CoUninitialize();
}

}  // namespace

List Latest() {
    Table& table = Shared();
    {
        std::lock_guard lock(table.gate);
        if (table.latest) return table.latest;
    }
    Publish(ListAppWindows());
    std::lock_guard lock(table.gate);
    return table.latest;
}

void Request(HWND target, UINT message) {
    Table& table = Shared();
    std::lock_guard lock(table.wakeGate);
    if (table.stopping) return;
    table.waiting.emplace(target, message);
    if (!table.worker.joinable()) table.worker = std::thread(Work);
    table.wake.notify_one();
}

void Stop() {
    Table& table = Shared();
    {
        std::lock_guard lock(table.wakeGate);
        table.stopping = true;
    }
    table.wake.notify_one();
    if (table.worker.joinable()) table.worker.join();
}

ProcessFacts Facts(HWND window, DWORD process) {
    Table& table = Shared();
    // A handle or a process number used again comes with another thread: both are compared before the entry is believed.
    const DWORD thread = GetWindowThreadProcessId(window, nullptr);
    {
        std::lock_guard lock(table.gate);
        auto at = table.known.find(window);
        if (at != table.known.end() && at->second.process == process && at->second.thread == thread) return at->second.facts;
    }
    ProcessFacts facts = ReadProcessFacts(process);
    std::lock_guard lock(table.gate);
    // One that could not be asked now may answer the next time.
    if (!facts.executable.empty()) table.known[window] = Entry{process, thread, facts};
    return facts;
}

}  // namespace otb::window_table
