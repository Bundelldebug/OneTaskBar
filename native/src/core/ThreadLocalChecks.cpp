#include "core/ThreadLocalChecks.h"
#include "core/ThreadLocal.h"
#include "ui/DockLook.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include "core/Json.h"
#include "core/Log.h"

namespace otb {
namespace {
std::atomic<unsigned> created{0}, destroyed{0};
struct Payload {
    std::vector<std::wstring> strings;
    unsigned identity = 0;
    Payload() { ++created; }
    ~Payload() { ++destroyed; }
};
}

static void CheckThreadStorage(auto& failures, auto& storage, auto& batch) {
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < 16; ++i) {
        workers.emplace_back([&, id = batch * 16 + i + 1] {
            if (storage.Peek()) {
                ++failures;
            }
            auto& own = storage.Get();
            own.identity = id;
            for (unsigned n = 0; n < 8; ++n) {
                own.strings.push_back(std::wstring(128, wchar_t(L'A' + n)));
            }
            SwitchToThread();
            if (storage.Get().identity != id || own.strings.size() != 8) {
                ++failures;
            }
            if (id % 3 == 0) {
                storage.Reset();
                if (storage.Peek()) {
                    ++failures;
                }
                storage.Get().identity = id;
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
}

static void CheckUnusedStorage(auto& check, auto& failures) {
    ThreadLocal<Payload> storage;
    check(L"Unaccessed storage does not construct a value", !storage.Peek() && created == 0);
    auto& main = storage.Get();
    main.identity = 9001;
    main.strings.push_back(L"main-thread value");
    check(L"Repeated access reuses the current thread's value", &storage.Get() == &main && created == 1);
    for (unsigned batch = 0; batch < 64; ++batch) {
        CheckThreadStorage(failures, storage, batch);
    }
    check(L"1024 exiting workers retain independent values and clean resets", failures == 0);
    check(L"Every worker destroys its vectors and strings exactly once", created == destroyed + 1);
    check(L"Worker exit cannot alter the main thread's value", main.identity == 9001 && main.strings.size() == 1);
    storage.Reset();
    storage.Reset();
    check(L"Explicit reset releases the main value exactly once", !storage.Peek() && created == destroyed);
    storage.Get();
}

static void WriteLifetimeReport(bool passed, Json& checks, DWORD before, DWORD after) {
    Json report = Json::Object();
    report.Set("gdiBefore", Json::Of(double(before)));
    report.Set("gdiAfter", Json::Of(double(after)));
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("created", Json::Of(double(created)));
    report.Set("destroyed", Json::Of(double(destroyed)));
    report.Set("scope", Json::Of(std::wstring(L"Owned thread-lifetime stress, 1024 workers, explicit reset and real vector/string destruction; no global input or live settings")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"thread-lifetime.json", std::ios::binary) << report.Serialize();
}

bool CheckThreadLifetime() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
        return false;
    }
    created = destroyed = 0;
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    std::atomic<unsigned> failures{0};
    {
        CheckUnusedStorage(check, failures);
    }
    check(L"Releasing the slot cleans up its remaining current value", created == destroyed);
    // Match the production sampling lifetime: a fresh worker per ink update.
    unsigned sampled = 0;
    auto sample = [&] {
        if (dock_look::SampleLuminance(RECT{0, 0, 32, 8}) >= 0) ++sampled;
    };
    std::thread(sample).join();
    const auto before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int i = 0; i < 64; ++i)
        std::thread(sample).join();
    const auto after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    check(L"All ink workers read the desktop", sampled == 65);
    check(L"Retired ink workers release their bitmap and DC", after <= before + 2);
    WriteLifetimeReport(passed, checks, before, after);
    return passed;
}
}
