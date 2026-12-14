#include "activity/ClockCommand.h"

#include <condition_variable>
#include <mutex>
#include <thread>
#include <shellapi.h>
#include <objbase.h>

namespace otb::clock_command {
namespace {
std::mutex gate;
std::condition_variable ready;
std::thread worker;
HANDLE stop = nullptr;
bool pending = false, completed = false;
HWND receiver = nullptr;
Result command;

void Run() {
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        Result next;
        HWND target = nullptr;
        {
            std::unique_lock<std::mutex> lock(gate);
            ready.wait(lock, [] { return (pending && !completed) || WaitForSingleObject(stop, 0) == WAIT_OBJECT_0; });
            if (WaitForSingleObject(stop, 0) == WAIT_OBJECT_0) break;
            next = command;
            target = receiver;
        }
        HWND window = clock_controls::Window();
        if (!window && !GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
            ShellExecuteW(nullptr, L"open", L"ms-clock:", nullptr, nullptr, SW_SHOWNOACTIVATE);
            for (int retry = 0; retry < 30 && !window; ++retry) {
                if (WaitForSingleObject(stop, 100) == WAIT_OBJECT_0) break;
                window = clock_controls::Window();
            }
        }
        next.ok = SUCCEEDED(initialized) && clock_controls::Invoke(window, next.target, next.action, stop);
        {
            std::lock_guard<std::mutex> lock(gate);
            command = std::move(next);
            completed = true;
        }
        PostMessageW(target, kResult, 0, 0);
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
}
struct Cleanup { ~Cleanup() { Shutdown(); } } cleanup;
}  // namespace

bool Submit(HWND target, const clock_controls::Target& item, clock_controls::Action action) {
    std::lock_guard<std::mutex> lock(gate);
    if (pending) return false;
    if (!stop) stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop) return false;
    if (!worker.joinable()) worker = std::thread(Run);
    command = Result{item, action, false};
    receiver = target;
    pending = true;
    completed = false;
    ready.notify_one();
    return true;
}
bool Take(Result& result) {
    std::lock_guard<std::mutex> lock(gate);
    if (!completed) return false;
    result = command;
    completed = pending = false;
    ready.notify_one();
    return true;
}
void Shutdown() {
    {
        std::lock_guard<std::mutex> lock(gate);
        if (stop) SetEvent(stop);
        ready.notify_all();
    }
    if (worker.joinable()) worker.join();
    if (stop) CloseHandle(stop);
    stop = nullptr;
    pending = completed = false;
    receiver = nullptr;
}
}  // namespace otb::clock_command
