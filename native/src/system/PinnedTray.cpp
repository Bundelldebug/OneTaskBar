#include "system/PinnedTray.h"
#include "system/PinnedTrayRead.h"
#include "system/TrayPixels.h"
#include "core/Log.h"
#include <atomic>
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

    void Wake() {
        std::lock_guard lock(mutex);
        dirty = true;
        ready.notify_one();
    }
    // Named class: the Windows UI Automation implementation must never get internal linkage with GCC.
    class Events final : public IUIAutomationStructureChangedEventHandler, public IUIAutomationPropertyChangedEventHandler {
    public:
        explicit Events(std::weak_ptr<State> state) : owner(std::move(state)) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
            if (!result)
                return E_POINTER;
            *result = nullptr;
            if (iid == IID_IUnknown || iid == __uuidof(IUIAutomationStructureChangedEventHandler))
                *result = static_cast<IUIAutomationStructureChangedEventHandler*>(this);
            else if (iid == __uuidof(IUIAutomationPropertyChangedEventHandler))
                *result = static_cast<IUIAutomationPropertyChangedEventHandler*>(this);
            if (!*result)
                return E_NOINTERFACE;
            AddRef();
            return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
        ULONG STDMETHODCALLTYPE Release() override {
            ULONG count = --references;
            if (!count)
                delete this;
            return count;
        }
        HRESULT STDMETHODCALLTYPE HandleStructureChangedEvent(IUIAutomationElement*, StructureChangeType, SAFEARRAY*) override {
            if (auto state = owner.lock())
                state->Wake();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement*, PROPERTYID, VARIANT) override {
            if (auto state = owner.lock())
                state->Wake();
            return S_OK;
        }
    private:
        std::atomic<ULONG> references{1};
        std::weak_ptr<State> owner;
    };

    void Run(std::shared_ptr<State> self) {
        HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            Com<IUIAutomation> automation;
            if (SUCCEEDED(initialized)) {
                CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), automation.PutVoid());
                if (!automation)
                    CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), automation.PutVoid());
            }
            if (auto limits = automation.As<IUIAutomation2>()) {
                limits->put_ConnectionTimeout(750);
                limits->put_TransactionTimeout(1000);
            }
            Com<IUIAutomationElement> root;
            Com<Events> events(new Events(self));
            HWND source = nullptr;
            std::vector<pinned_detail::Entry> entries;
            tray_detail::Frame frame;
            ULONGLONG lastScan = 0;
            auto nextRead = std::chrono::steady_clock::now();
            while (automation) {
                bool discover = false, visible = false;
                std::deque<Command> pending;
                {
                    std::unique_lock lock(mutex);
                    // Coalesce status/name events. Only an actual user action or shutdown needs an early wake.
                    if (commands.empty())
                        ready.wait_until(lock, nextRead, [&] { return stop || !commands.empty(); });
                    if (stop)
                        break;
                    for (HWND window : windows)
                        visible = visible || IsWindowVisible(window);
                    discover = dirty;
                    dirty = false;
                    pending.swap(commands);
                }
                HWND current = fixture ? (IsWindow(fixture) ? fixture : nullptr) : FindWindowW(L"Shell_TrayWnd", nullptr);
                if (source != current) {
                    if (root)
                        automation->RemoveAllEventHandlers();
                    root.Reset();
                    entries.clear();
                    source = current;
                    discover = true;
                    if (source && SUCCEEDED(automation->ElementFromHandle(source, root.Put())) && root) {
                        automation->AddStructureChangedEventHandler(root.Get(), TreeScope_Subtree, nullptr, events.Get());
                    }
                }
                // Events normally drive discovery. The slow fallback also handles missed Explorer events/restarts.
                if (visible && (discover || GetTickCount64() - lastScan >= 30000)) {
                    auto next = pinned_detail::Read(automation.Get(), source, fixture != nullptr);
                    for (auto& entry : next)
                        for (const auto& old : entries)
                            if (old.item.key == entry.item.key) {
                                entry.item.image = old.item.image;
                                if (EqualRect(&old.bounds, &entry.bounds))
                                    entry.hash = old.hash;
                                break;
                            }
                    entries = std::move(next);
                    automation->RemoveAllEventHandlers();
                    if (root)
                        automation->AddStructureChangedEventHandler(root.Get(), TreeScope_Subtree, nullptr, events.Get());
                    PROPERTYID geometry[] = {UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId};
                    if (root)
                        automation->AddPropertyChangedEventHandlerNativeArray(root.Get(), TreeScope_Element, nullptr, events.Get(), geometry, 2);
                    PROPERTYID properties[] = {UIA_NamePropertyId, UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId};
                    // App titles and the Windows clock must not trigger a full notification-area scan.
                    for (const auto& entry : entries)
                        automation->AddPropertyChangedEventHandlerNativeArray(entry.element.Get(), TreeScope_Element, nullptr, events.Get(), properties, 3);
                    lastScan = GetTickCount64();
                    std::lock_guard lock(mutex);
                    ++counts.scans;
                } else if (discover) {
                    // A hidden host does no provider work; its first reveal must still refresh.
                    lastScan = 0;
                }
                for (const auto& command : pending) {
                    bool acted = false;
                    for (auto& entry : entries)
                        if (entry.item.key == command.key) {
                            acted = pinned_detail::Activate(automation.Get(), entry, source, command.context, fixture != nullptr);
                            break;
                        }
                    std::lock_guard lock(mutex);
                    if (acted)
                        ++counts.actions;
                    else
                        ++counts.rejected;
                }
                // Discovery can outlive a hide/conceal request. Do not use its old visibility snapshot.
                {
                    std::lock_guard lock(mutex);
                    visible = false;
                    for (HWND window : windows)
                        visible = visible || IsWindowVisible(window);
                }
                if (visible && !entries.empty() && frame.Read(source)) {
                    for (auto& entry : entries) {
                        uint64_t hash = frame.Hash(entry.bounds);
                        if (hash && hash != entry.hash) {
                            auto image = tray_detail::Extract(frame, entry.bounds);
                            // A transient empty capture must not turn an existing status icon blank.
                            if (image.width) {
                                entry.item.image = std::move(image);
                                entry.hash = hash;
                            }
                        }
                    }
                    std::lock_guard lock(mutex);
                    ++counts.captures;
                }
                if (visible || !source) {
                    std::lock_guard lock(mutex);
                    bool changed = items.size() != entries.size();
                    for (size_t i = 0; !changed && i < items.size(); ++i)
                        changed = !(items[i] == entries[i].item);
                    if (changed) {
                        items.clear();
                        for (const auto& entry : entries)
                            items.push_back(entry.item);
                        ++counts.publications;
                        for (HWND window : windows)
                            PostMessageW(window, kChanged, 0, 0);
                    }
                }
                nextRead = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            }
            if (automation)
                automation->RemoveAllEventHandlers();
            if (GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER", nullptr, 0))
                Log("pinned-tray", "scans=" + std::to_string(counts.scans) + " captures=" + std::to_string(counts.captures) +
                    " publications=" + std::to_string(counts.publications));
        }
        if (SUCCEEDED(initialized))
            CoUninitialize();
    }
};

PinnedTraySource::PinnedTraySource() : PinnedTraySource(nullptr) {}
PinnedTraySource::PinnedTraySource(HWND fixture) : state(std::make_shared<State>()) {
    state->fixture = fixture;
    auto shared = state;
    state->worker = std::thread([shared] { shared->Run(shared); });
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
