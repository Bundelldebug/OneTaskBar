#include "system/PowerMode.h"

#include <windows.h>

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

}  // namespace

bool powermode::Available() { return Load().get && Load().set; }

bool powermode::Efficient() {
    GUID current{};
    return Available() && Load().get(&current) == ERROR_SUCCESS && IsEqualGUID(current, kEfficient);
}

bool powermode::SetEfficient(bool on) {
    if (!Available()) return false;
    GUID current{};
    Load().get(&current);
    if (on && !IsEqualGUID(current, kEfficient)) previous = current;
    GUID target = on ? kEfficient : previous;
    if (Load().set(target) != ERROR_SUCCESS) return false;
    return Efficient() == on;
}

}  // namespace otb
