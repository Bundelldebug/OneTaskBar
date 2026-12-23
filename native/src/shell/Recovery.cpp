#include "shell/Recovery.h"

#include <algorithm>
#include <fstream>
#include <stdexcept>

#include "core/Log.h"
#include "ui/Loc.h"

namespace otb::recovery {

namespace {

constexpr ULONGLONG kWindow = 10 * 60 * 1000;
constexpr size_t kMost = 3;

std::wstring StartsFile() { return DataFolder() + L"\\native-restarts.txt"; }

ULONGLONG Now() {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    return ((ULONGLONG(now.dwHighDateTime) << 32) | now.dwLowDateTime) / 10000;
}

// The earlier starts are kept in a file: each start is another process.
bool AllowNow() {
    std::vector<ULONGLONG> starts;
    {
        std::ifstream file(StartsFile().c_str());
        for (ULONGLONG at = 0; file >> at;) starts.push_back(at);
    }
    const bool allowed = Allow(starts, Now());
    std::ofstream file(StartsFile().c_str(), std::ios::trunc);
    for (ULONGLONG at : starts) file << at << '\n';
    // Without a record the limit cannot hold: rather stay down than start for ever.
    return allowed && file.good();
}

bool Isolated() { return GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) != 0; }

std::wstring Fault() {
    wchar_t name[16] = L"";
    if (Isolated()) GetEnvironmentVariableW(L"ONETASKBAR_FAULT", name, 16);
    return name;
}

}  // namespace

bool Crashed(DWORD exitCode) {
    // abort() ends with 3; an unhandled exception with its own code, which has both top bits set.
    if (exitCode == 3 || exitCode == DWORD(kRestart)) return true;
    // Stop-Process ends with -1; Ctrl+C, a failed start during sign-out.
    for (DWORD wanted : {0xFFFFFFFFul, 0xC000013Aul, 0xC0000142ul, 0xC000026Bul})
        if (exitCode == wanted) return false;
    return (exitCode & 0xC0000000ul) == 0xC0000000ul || exitCode == 0x20474343ul;
}

bool Allow(std::vector<ULONGLONG>& starts, ULONGLONG now) {
    std::erase_if(starts, [now](ULONGLONG at) { return at > now || now - at > kWindow; });
    if (starts.size() >= kMost) return false;
    starts.push_back(now);
    return true;
}

void StartAgain(const std::wstring& arguments) {
    if (GetSystemMetrics(SM_SHUTTINGDOWN)) return;
    if (!AllowNow()) {
        Log("recovery", "not started again: it ended too often in ten minutes");
        if (!Isolated())
            MessageBoxW(nullptr, loc::T(L"One TaskBar가 짧은 시간에 여러 번 멈춰서 다시 켜지 않았습니다.\nWindows 작업 표시줄을 되돌려 놓았습니다. 시작 메뉴에서 One TaskBar를 다시 켤 수 있습니다.").c_str(),
                        L"One TaskBar", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
        return;
    }
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring line = L"\"" + std::wstring(self) + L"\" " + arguments;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        Log("recovery", "start failed " + std::to_string(GetLastError()));
        return;
    }
    Log("recovery", "started again as " + std::to_string(process.dwProcessId));
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

bool DeviceGone(HRESULT hr) {
    switch (DWORD(hr)) {
    case 0x887A0005:  // DXGI_ERROR_DEVICE_REMOVED
    case 0x887A0006:  // DXGI_ERROR_DEVICE_HUNG
    case 0x887A0007:  // DXGI_ERROR_DEVICE_RESET
    case 0x887A0020:  // DXGI_ERROR_DRIVER_INTERNAL_ERROR
    case 0x8899000C:  // D2DERR_RECREATE_TARGET
        return true;
    }
    return false;
}

void DeviceLost(HRESULT hr) {
    static bool told = false;
    if (told) return;
    told = true;
    Log("recovery", "the drawing device is gone " + std::to_string(long(hr)) + ": starting again with a new one");
    PostQuitMessage(kRestart);
}

void ArmFault(HWND window) {
    if (!Fault().empty()) SetTimer(window, kFaultTimer, 4000, nullptr);
}

void RaiseFault() {
    const std::wstring fault = Fault();
    Log("recovery", "check: raising " + Narrow(fault));
    if (fault == L"device") DeviceLost(HRESULT(0x887A0005));
    if (fault == L"crash") *reinterpret_cast<volatile int*>(8) = 1;
    if (fault == L"error") throw std::runtime_error("recovery check");
}

bool SelfTest() {
    bool passed = true;
    auto check = [&passed](bool ok, const char* name) {
        Log("recovery-test", std::string(ok ? "pass " : "FAIL ") + name);
        passed = passed && ok;
    };
    check(Crashed(0xC0000005) && Crashed(0xC0000409) && Crashed(0xC0000374) && Crashed(3), "crashes start again");
    check(!Crashed(0) && !Crashed(1) && !Crashed(0xFFFFFFFF) && !Crashed(0xC000013A), "wanted ends do not");
    std::vector<ULONGLONG> starts;
    const ULONGLONG at = 100000000;
    check(Allow(starts, at) && Allow(starts, at + 1000) && Allow(starts, at + 2000), "three starts in a row");
    check(!Allow(starts, at + 3000) && starts.size() == 3, "not a fourth");
    check(Allow(starts, at + kWindow + 500), "again once ten minutes have passed");
    check(DeviceGone(HRESULT(0x887A0005)) && DeviceGone(HRESULT(0x8899000C)) && !DeviceGone(E_FAIL) && !DeviceGone(S_OK), "lost device codes");
    return passed;
}

}  // namespace otb::recovery
