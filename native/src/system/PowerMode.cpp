#include "system/PowerMode.h"

#include "core/Background.h"
#include <windows.h>
#include <powrprof.h>

#include <atomic>
#include <thread>

namespace otb {

namespace {

// {961CC777-2547-4F9D-8174-7D86181B8A7A}: "best power efficiency".
const GUID kEfficient = {0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}};

using GetOverlay = DWORD(WINAPI*)(GUID*);
using SetOverlay = DWORD(WINAPI*)(GUID);

struct Api {
    GetOverlay get = nullptr;
    SetOverlay set = nullptr;
};

const Api& Load() {
    static Api api = [] {
        Api result;
        HMODULE module = LoadLibraryW(L"powrprof.dll");
        if (module) {
            result.get = reinterpret_cast<GetOverlay>(GetProcAddress(module, "PowerGetEffectiveOverlayScheme"));
            result.set = reinterpret_cast<SetOverlay>(GetProcAddress(module, "PowerSetActiveOverlayScheme"));
        }
        return result;
    }();
    return api;
}

GUID previous{};  // the mode to go back to (GUID_NULL: balanced)

// What the power service last answered. Asking it goes over RPC and can take seconds while the service is busy, and the
// answer is wanted by every frame quick settings draws, so it is asked on a worker and kept.
std::atomic<bool> efficient{false}, asking{false};
std::atomic<ULONGLONG> asked{0};

bool Ask() {
    GUID current{};
    bool value = Load().get && Load().get(&current) == ERROR_SUCCESS && IsEqualGUID(current, kEfficient);
    efficient = value;
    asked = GetTickCount64();
    return value;
}

}  // namespace

bool powermode::Available() { return Load().get && Load().set; }

bool powermode::Efficient() {
    if (!Available()) return false;
    if ((asked == 0 || GetTickCount64() - asked >= 2000) && !asking.exchange(true))
        background::Run("PowerMode.Efficient", [] {
            Ask();
            asking = false;
        });
    return efficient;
}

bool powermode::SetEfficient(bool on) {
    if (!Available()) return false;
    GUID current{};
    Load().get(&current);
    if (on && !IsEqualGUID(current, kEfficient)) previous = current;
    GUID target = on ? kEfficient : previous;
    if (Load().set(target) != ERROR_SUCCESS) return false;
    return Ask() == on;
}

}  // namespace otb

namespace otb {

namespace {
using GetActual = DWORD(WINAPI*)(GUID*);
GetActual Actual() {
    static GetActual function = [] {
        HMODULE module = LoadLibraryW(L"powrprof.dll");
        return module ? reinterpret_cast<GetActual>(GetProcAddress(module, "PowerGetActualOverlayScheme")) : nullptr;
    }();
    return function;
}
const GUID kPerformance = {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}};
}  // namespace

std::vector<powermode::Choice> powermode::Modes() {
    return {{kEfficient, L"최고 전력 효율"}, {GUID{}, L"균형 조정"}, {kPerformance, L"최고 성능"}};
}

bool powermode::ReadMode(GUID& selected) {
    // ReadPerformanceMode: the chosen overlay (else the effective one).
    GUID actual{}, effective{};
    bool haveActual = Actual() && Actual()(&actual) == ERROR_SUCCESS;
    bool haveEffective = Load().get && Load().get(&effective) == ERROR_SUCCESS;
    if (!haveActual && !haveEffective) return false;
    selected = haveActual ? actual : effective;
    return true;
}

bool powermode::SetMode(const GUID& mode) {
    if (!Load().set || Load().set(mode) != ERROR_SUCCESS) return false;
    GUID now{};
    return ReadMode(now) && IsEqualGUID(now, mode);
}

std::vector<powermode::Choice> powermode::Plans() {
    std::vector<Choice> result;
    GUID current{};
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) == ERROR_SUCCESS && active) {
        current = *active;
        LocalFree(active);
    }
    for (ULONG index = 0; index < 64; ++index) {
        GUID id{};
        DWORD size = sizeof(id);
        if (PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, index, reinterpret_cast<UCHAR*>(&id), &size) != ERROR_SUCCESS) break;
        wchar_t name[512] = L"";
        DWORD bytes = sizeof(name);
        PowerReadFriendlyName(nullptr, &id, nullptr, nullptr, reinterpret_cast<UCHAR*>(name), &bytes);
        result.push_back({id, name, IsEqualGUID(id, current) != FALSE});
    }
    return result;
}

bool powermode::SetPlan(const GUID& plan) { return PowerSetActiveScheme(nullptr, &plan) == ERROR_SUCCESS; }

}  // namespace otb
