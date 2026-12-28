#include "system/PinnedTray.h"
#include "system/PinnedTrayRead.h"
#include "system/AutomationClient.h"
#include "system/TrayPixels.h"
#include "core/Log.h"
#include "core/WorkProfile.h"
#include "system/TrayChanges.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace otb {
struct PinnedTraySource::State {
    std::mutex mutex;
    std::condition_variable ready;
    bool stop = false, dirty = true;
    HWND fixture = nullptr;
    std::vector<HWND> windows;
    std::vector<PinnedTrayItem> items;
    struct Command { std::wstring key; bool context; };
    std::deque<Command> commands;
    Counters counts;
    std::thread worker;

    bool Visible() const {
        for (HWND window : windows)
            if (IsWindowVisible(window))
                return true;
        return false;
    }

    void Publish(const std::vector<pinned_detail::Entry>& entries) {
        std::lock_guard lock(mutex);
        if (stop)
            return;
        bool changed = items.size() != entries.size();
        for (size_t i = 0; !changed && i < items.size(); ++i)
            changed = !(items[i] == entries[i].item);
        if (!changed)
            return;
        items.clear();
        for (const auto& entry : entries)
            items.push_back(entry.item);
        ++counts.publications;
        for (HWND window : windows)
            PostMessageW(window, kChanged, 0, 0);
    }

private:
    std::vector<RECT> systemButtons;  // Windows' own tray buttons as last read; the worker's

    void ReconcileTrayEntry(pinned_detail::Query& query, auto& automation, HWND& source, auto& entries, auto& changes, ULONGLONG& nextScan, bool& refresh) {
        const bool due = refresh || GetTickCount64() >= nextScan;
        refresh = changes.Poll([&](HWND window, LONG object, LONG child) {
            WorkSpan span("tray names");
            return pinned_detail::ConcernsPin(systemButtons, window, object, child);
        }, due);
        if (refresh || GetTickCount64() >= nextScan) {
            WorkSpan span("tray pins");
            std::vector<RECT> own;
            auto next = query.Read(automation.Get(), source, fixture != nullptr, &own);
            if (next)
                systemButtons = std::move(own);
            // Provider timeout is not an empty tray. Retain the last complete list until retry.
            if (next) {
                for (auto& entry : *next) {
                    for (auto& old : entries) {
                        if (old.item.key != entry.item.key)
                            continue;
                        entry.item.image = std::move(old.item.image);
                        if (EqualRect(&old.bounds, &entry.bounds))
                            entry.hash = old.hash;
                        break;
                    }
                }
                entries = std::move(*next);
            }
            refresh = false;
            nextScan = GetTickCount64() + (next ? changes.FallbackMs() : 3000);
            std::lock_guard lock(mutex);
            ++counts.scans;
        }
    }

    void HashTrayEntry(auto& entries, auto& frame) {
        WorkSpan span("tray pictures");
        for (auto& entry : entries) {
            const uint64_t hash = frame.Hash(entry.bounds);
            if (hash && hash != entry.hash) {
                auto image = tray_detail::Extract(frame, entry.bounds);
                if (image.width) {
                    entry.item.image = std::move(image);
                    entry.hash = hash;
                }
            }
        }
        std::lock_guard lock(mutex);
        ++counts.captures;
    }

    void PerformTrayAction(auto& automation, HWND& source, auto& entries, bool& refresh, auto& command) {
        bool acted = false;
        for (auto& entry : entries) {
            if (entry.item.key == command.key) {
                acted = pinned_detail::Activate(automation.Get(), entry, source, command.context, fixture != nullptr);
                break;
            }
        }
        std::lock_guard lock(mutex);
        if (acted) {
            ++counts.actions;
        } else {
            ++counts.rejected;
            refresh = true;
        }
    }

    bool CollectVisibleEntries(HWND& source, auto& entries, auto& frame, auto& nextRead, bool& visible) {
        {
            std::lock_guard lock(mutex);
            if (stop)
                return true;
            visible = visible && Visible();
        }
        if (visible && !entries.empty() && frame.Read(source)) {
            HashTrayEntry(entries, frame);
        }
        if (visible || !source)
            Publish(entries);
        nextRead = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        return false;
    }

    void ReadCurrentTray(HWND& source, auto& entries, auto& changes, auto& frame, bool& refresh, bool& visible) {
        HWND current = fixture ? (IsWindow(fixture) ? fixture : nullptr) : FindWindowW(L"Shell_TrayWnd", nullptr);
        if (source != current) {
            entries.clear();
            source = current;
            refresh = true;
        }
        changes.Watch(visible ? source : nullptr);
        if (!visible) {
            refresh = true;
            frame.Clear();
        }
    }

    void ReadTraySource(auto& automation) {
        HWND source = nullptr;
        std::vector<pinned_detail::Entry> entries;
        pinned_detail::Query query;
        tray_detail::Changes changes;
        tray_detail::Frame frame;
        ULONGLONG nextScan = 0;
        bool refresh = true;
        auto nextRead = std::chrono::steady_clock::now();
        while (automation) {
            bool visible = false;
            std::deque<Command> pending;
            {
                std::unique_lock lock(mutex);
                ready.wait_until(lock, nextRead, [&] { return stop || !commands.empty(); });
                if (stop)
                    break;
                visible = Visible();
                refresh |= dirty;
                dirty = false;
                pending.swap(commands);
            }
            // A click must not trigger a second capture or postpone the periodic one.
            const bool sample = std::chrono::steady_clock::now() >= nextRead;
            ReadCurrentTray(source, entries, changes, frame, refresh, visible);
            if (sample && visible && source) {
                ReconcileTrayEntry(query, automation, source, entries, changes, nextScan, refresh);
            }
            for (const auto& command : pending) {
                PerformTrayAction(automation, source, entries, refresh, command);
            }
            if (!sample)
                continue;
            if (CollectVisibleEntries(source, entries, frame, nextRead, visible)) break;
        }
        if (GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER", nullptr, 0))
            Log("pinned-tray", "scans=" + std::to_string(counts.scans) + " captures=" + std::to_string(counts.captures) +
                " publications=" + std::to_string(counts.publications));
    }

public:

    void Run() {
        HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            auto automation = SUCCEEDED(initialized) ? CreateAutomationClient() : nullptr;
            ReadTraySource(automation);
        }
        if (SUCCEEDED(initialized))
            CoUninitialize();
    }
};

PinnedTraySource::PinnedTraySource() : PinnedTraySource(nullptr) {}
PinnedTraySource::PinnedTraySource(HWND fixture) : state(std::make_shared<State>()) {
    state->fixture = fixture;
    auto shared = state;
    state->worker = std::thread([shared] { shared->Run(); });
}
PinnedTraySource::~PinnedTraySource() {
    {
        std::lock_guard lock(state->mutex);
        state->stop = true;
        state->ready.notify_one();
    }
    if (state->worker.joinable())
        state->worker.join();
}
void PinnedTraySource::Subscribe(HWND window) {
    std::lock_guard lock(state->mutex);
    for (HWND old : state->windows)
        if (old == window)
            return;
    state->windows.push_back(window);
    state->dirty = true;
    state->ready.notify_one();
    PostMessageW(window, kChanged, 0, 0);
}
void PinnedTraySource::Unsubscribe(HWND window) {
    std::lock_guard lock(state->mutex);
    std::erase(state->windows, window);
}
std::vector<PinnedTrayItem> PinnedTraySource::Items() const {
    std::lock_guard lock(state->mutex);
    return state->items;
}
void PinnedTraySource::Invoke(const std::wstring& key, bool context) {
    std::lock_guard lock(state->mutex);
    if (state->commands.size() < 16) {
        state->commands.push_back({key, context});
        state->ready.notify_one();
    }
}
PinnedTraySource::Counters PinnedTraySource::Counts() const {
    std::lock_guard lock(state->mutex);
    return state->counts;
}
std::shared_ptr<PinnedTraySource> PinnedTraySource::ForFixture(HWND root) {
    DWORD process = 0;
    GetWindowThreadProcessId(root, &process);
    if (!root || process != GetCurrentProcessId() || !GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return {};
    return std::shared_ptr<PinnedTraySource>(new PinnedTraySource(root));
}
}
