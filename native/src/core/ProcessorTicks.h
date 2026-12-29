#pragma once
#include <windows.h>

namespace otb {

// A clock that runs at the processor's rated speed, to set the cycles Windows counts for a thread against. For the
// profiles in the log only. x64 has it as an instruction; ARM64 programs may not read the cycle counter, so there it is
// the time that has passed at the rated speed.
inline unsigned long long ProcessorTicks() {
#if defined(__x86_64__)
    return __builtin_ia32_rdtsc();
#else
    static const double perCount = [] {
        DWORD megahertz = 0, size = sizeof(megahertz);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz", RRF_RT_REG_DWORD, nullptr, &megahertz, &size) != ERROR_SUCCESS ||
            megahertz == 0)
            megahertz = 3000;
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        return double(megahertz) * 1e6 / double(frequency.QuadPart);
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<unsigned long long>(double(now.QuadPart) * perCount);
#endif
}

}  // namespace otb
