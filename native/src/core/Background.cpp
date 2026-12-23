#include "core/Background.h"

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

#include "core/Com.h"
#include "core/Log.h"

namespace otb::background {

namespace {

struct Pool {
    std::mutex gate;
    std::condition_variable changed;
    std::map<std::string, int> running;
    int failed = 0;
    bool closing = false;
};

// Never destroyed: work that outlives Finish still reports here while the process ends.
Pool& Shared() {
    static Pool* pool = new Pool;
    return *pool;
}

void Failed(const char* name, const std::string& why) {
    Log("background", std::string(name) + " failed: " + why);
    std::lock_guard lock(Shared().gate);
    ++Shared().failed;
}

void Guarded(const char* name, const std::function<void()>& work) {
    try {
        work();
    } catch (const HrError& error) {
        Failed(name, std::string(error.what) + " hr=" + std::to_string(long(error.hr)));
    } catch (const std::exception& error) {
        Failed(name, error.what());
    } catch (...) {
        Failed(name, "unknown exception");
    }
}

void Left(const char* name) {
    Pool& pool = Shared();
    std::lock_guard lock(pool.gate);
    if (auto at = pool.running.find(name); at != pool.running.end() && --at->second == 0) pool.running.erase(at);
    pool.changed.notify_all();
}

}  // namespace

void Start(const char* name, std::function<void()> work) {
    {
        std::lock_guard lock(Shared().gate);
        ++Shared().running[name];
    }
    try {
        std::thread([name, work = std::move(work)]() mutable {
            Guarded(name, work);
            work = nullptr;  // what it held goes before Finish may go on
            Left(name);
        }).detach();
    } catch (const std::system_error& error) {
        Failed(name, error.what());
        Left(name);
    }
}

bool Pause(DWORD milliseconds) {
    Pool& pool = Shared();
    std::unique_lock lock(pool.gate);
    return !pool.changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [&pool] { return pool.closing; });
}

void Finish(DWORD milliseconds) {
    Pool& pool = Shared();
    std::unique_lock lock(pool.gate);
    pool.closing = true;
    pool.changed.notify_all();
    if (pool.changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [&pool] { return pool.running.empty(); })) return;
    std::string names;
    for (const auto& [name, count] : pool.running) names += " " + name;
    lock.unlock();
    Log("background", "still running at the end:" + names);
}

bool SelfTest() {
    Pool& pool = Shared();
    bool paused = true;
    Run("test-throw", [] { throw std::runtime_error("expected"); });
    Run("test-hr", [] { throw HrError{E_FAIL, "expected"}; });
    Run("test-pause", [&paused] { paused = Pause(20000); });
    Sleep(200);
    const ULONGLONG before = GetTickCount64();
    Finish(3000);
    const ULONGLONG took = GetTickCount64() - before;
    std::lock_guard lock(pool.gate);
    const bool passed = pool.failed == 2 && pool.running.empty() && !paused && took < 1000;
    Log("background-test", std::string(passed ? "pass" : "FAIL") + " failed=" + std::to_string(pool.failed) + " took=" + std::to_string(took));
    return passed;
}

}  // namespace otb::background
