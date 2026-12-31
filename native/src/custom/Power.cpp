#include "custom/Power.h"

#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>
#include <batclass.h>
#include <cfgmgr32.h>
#include <devguid.h>
#include <initguid.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/WorkProfile.h"
#include "shell/DataStore.h"

namespace otb::custom {
namespace {
DEFINE_GUID(kBatteryClass, 0x72631e54, 0x78a4, 0x11d0, 0xbc, 0xf7, 0x00, 0xaa, 0x00, 0xb7, 0xb3, 0x2a);

DEFINE_GUID(kMeterClass, 0xe849804e, 0xc719, 0x43d8, 0xac, 0x88, 0x96, 0xb8, 0x94, 0xc1, 0x91, 0xe2);  // GUID_DEVICE_POWER_METER

std::mutex gate;
std::condition_variable powerWake;
std::thread powerWorker;
bool stopping = false;
bool flowPending = false, sensorsPending = false;
std::wstring batteryPath;
double flowCached = NAN;
ULONGLONG flowUntil = 0;

std::wstring FindBattery() {
    HDEVINFO set = SetupDiGetClassDevsW(&kBatteryClass, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return L"";
    std::wstring path;
    SP_DEVICE_INTERFACE_DATA data{sizeof(data)};
    if (SetupDiEnumDeviceInterfaces(set, nullptr, &kBatteryClass, 0, &data)) {
        DWORD required = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &data, nullptr, 0, &required, nullptr);
        if (required) {
            std::vector<BYTE> buffer(required);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (SetupDiGetDeviceInterfaceDetailW(set, &data, detail, required, nullptr, nullptr)) path = detail->DevicePath;
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    return path;
}

double QueryFlow() {
    if (batteryPath.empty()) batteryPath = FindBattery();
    if (batteryPath.empty()) return NAN;
    HANDLE device = CreateFileW(batteryPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (device == INVALID_HANDLE_VALUE) {
        batteryPath.clear();
        return NAN;
    }
    double result = NAN;
    DWORD wait = 0, tag = 0, returned = 0;
    if (DeviceIoControl(device, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof(wait), &tag, sizeof(tag), &returned, nullptr) && tag) {
        BATTERY_WAIT_STATUS request{};
        request.BatteryTag = tag;
        BATTERY_STATUS status{};
        if (DeviceIoControl(device, IOCTL_BATTERY_QUERY_STATUS, &request, sizeof(request), &status, sizeof(status), &returned, nullptr)) {
            LONG rate = status.Rate;
            if (rate != LONG(0x80000000)) result = rate / 1000.0;
        }
    }
    CloseHandle(device);
    return result;
}

// Desktop estimate.
double meterWatts = -1, gpuWatts = -1, load = .1;
ULONGLONG lastIdle = 0, lastTotal = 0, sensorsUntil = 0;
std::atomic<bool> busy{false};
bool noMeter = false, noSmi = false;
PDH_HQUERY meterQuery = nullptr;
PDH_HCOUNTER meterCounter = nullptr;
std::wstring smi;

ULONGLONG Ticks(const FILETIME& time) { return (ULONGLONG(time.dwHighDateTime) << 32) | time.dwLowDateTime; }

void UpdateLoad() {
    FILETIME idle, kernel, user;
    if (!GetSystemTimes(&idle, &kernel, &user)) return;
    ULONGLONG total = Ticks(kernel) + Ticks(user), quiet = Ticks(idle);
    if (lastTotal && total > lastTotal) {
        double span = double(total - lastTotal), busyTime = span - double(quiet - lastIdle);
        load = std::clamp(busyTime / span, 0.0, 1.0);
    }
    if (!lastTotal || total - lastTotal > 20000000ull) {
        lastTotal = total;
        lastIdle = quiet;
    }
}

// The counters below are those of Windows' power meter devices. Asking for them reads every counter's name on the PC
// (a third of a second of work), so a PC without such a device is not asked.
bool MeterPresent() {
    ULONG size = 0;
    GUID meters = kMeterClass;
    return CM_Get_Device_Interface_List_SizeW(&size, &meters, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || size > 1;
}

double ReadMeter() {
    if (noMeter) return -1;
    if (!meterQuery) {
        if (!MeterPresent() ||
            PdhOpenQueryW(nullptr, 0, &meterQuery) != ERROR_SUCCESS ||
            PdhAddEnglishCounterW(meterQuery, L"\\Power Meter(*)\\Power", 0, &meterCounter) != ERROR_SUCCESS) {
            noMeter = true;
            return -1;
        }
        PdhCollectQueryData(meterQuery);
        return -1;
    }
    if (PdhCollectQueryData(meterQuery) != ERROR_SUCCESS) return -1;
    DWORD size = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(meterCounter, PDH_FMT_DOUBLE, &size, &count, nullptr) != PDH_MORE_DATA || !size) {
        noMeter = true;
        return -1;
    }
    std::vector<BYTE> buffer(size);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    if (PdhGetFormattedCounterArrayW(meterCounter, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS) return -1;
    double sum = 0;
    for (DWORD i = 0; i < count; ++i) sum += items[i].FmtValue.doubleValue;
    return sum > 0 ? sum / 1000.0 : -1;  // milliwatts
}

static double ReadNvidiaProcess(HANDLE& readPipe, auto& process) {
    // Drain the stdout pipe before waiting on the process so a full pipe buffer cannot deadlock.
    std::string output;
    const ULONGLONG deadline = GetTickCount64() + 2500;
    char chunk[256];
    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr)) break;
        if (available > 0) {
            DWORD got = 0;
            if (!ReadFile(readPipe, chunk, std::min<DWORD>(sizeof(chunk), available), &got, nullptr) || !got) break;
            output.append(chunk, got);
            continue;
        }
        if (WaitForSingleObject(process.hProcess, 20) == WAIT_OBJECT_0) {
            DWORD got = 0;
            while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available > 0 &&
                   ReadFile(readPipe, chunk, std::min<DWORD>(sizeof(chunk), available), &got, nullptr) && got) {
                output.append(chunk, got);
            }
            break;
        }
        if (GetTickCount64() >= deadline) {
            TerminateProcess(process.hProcess, 1);
            output.clear();
            break;
        }
    }
    CloseHandle(readPipe);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    double sum = 0;
    bool any = false;
    size_t at = 0;
    while (at < output.size()) {
        size_t end = output.find_first_of("\r\n", at);
        std::string part = output.substr(at, end == std::string::npos ? std::string::npos : end - at);
        char* stop = nullptr;
        double value = strtod(part.c_str(), &stop);
        if (stop != part.c_str()) {
            sum += value;
            any = true;
        }
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return any ? sum : -1;
}

// The driver's own library, which nvidia-smi itself reads through. It is asked in this process: starting nvidia-smi every
// three seconds cost a new process, about 40 ms of processor time and a disk look-up each time.
struct NvidiaLibrary {
    using Init = int(__cdecl*)();
    using GetCount = int(__cdecl*)(unsigned*);
    using GetHandle = int(__cdecl*)(unsigned, void**);
    using GetPower = int(__cdecl*)(void*, unsigned*);
    GetCount count = nullptr;
    GetHandle handle = nullptr;
    GetPower power = nullptr;
    bool ready = false;

    NvidiaLibrary() {
        HMODULE module = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) return;
        auto init = reinterpret_cast<Init>(GetProcAddress(module, "nvmlInit_v2"));
        count = reinterpret_cast<GetCount>(GetProcAddress(module, "nvmlDeviceGetCount_v2"));
        handle = reinterpret_cast<GetHandle>(GetProcAddress(module, "nvmlDeviceGetHandleByIndex_v2"));
        power = reinterpret_cast<GetPower>(GetProcAddress(module, "nvmlDeviceGetPowerUsage"));
        ready = init && count && handle && power && init() == 0;
    }

    // The sum over the cards that report one, in watts; -1 when none does.
    double Read() const {
        unsigned cards = 0;
        if (!ready || count(&cards) != 0) return -1;
        double sum = 0;
        bool any = false;
        for (unsigned index = 0; index < cards; ++index) {
            void* card = nullptr;
            unsigned milliwatts = 0;
            if (handle(index, &card) != 0 || power(card, &milliwatts) != 0) continue;
            sum += milliwatts / 1000.0;
            any = true;
        }
        return any ? sum : -1;
    }
};

double ReadNvidiaSmi() {
    if (noSmi) return -1;
    if (smi.empty()) {
        wchar_t path[MAX_PATH];
        for (const wchar_t* candidate : {L"%SystemRoot%\\System32\\nvidia-smi.exe", L"%ProgramFiles%\\NVIDIA Corporation\\NVSMI\\nvidia-smi.exe"}) {
            ExpandEnvironmentStringsW(candidate, path, MAX_PATH);
            if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
                smi = path;
                break;
            }
        }
        if (smi.empty()) {
            noSmi = true;
            return -1;
        }
    }
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &inherit, 0)) return -1;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW start{sizeof(start)};
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = writePipe;
    start.hStdError = writePipe;
    PROCESS_INFORMATION process{};
    std::wstring line = L"\"" + smi + L"\" --query-gpu=power.draw --format=csv,noheader,nounits";
    bool started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process);
    CloseHandle(writePipe);
    if (!started) {
        CloseHandle(readPipe);
        noSmi = true;
        return -1;
    }
    return ReadNvidiaProcess(readPipe, process);
}

double ReadNvidia() {
    static const NvidiaLibrary library;
    const double watts = library.Read();
    // An older driver without the library, or a driver that was just replaced: ask its program, as before.
    return watts >= 0 ? watts : ReadNvidiaSmi();
}
}  // namespace

namespace {
bool averagePower = false;
// Integrate the last known sensor value by elapsed time. Extra paints never weight a sample twice.
struct PowerWindow {
    ULONGLONG start = 0, last = 0;
    double sum = 0, previous = 0, shown = 0;
    int source = 0;

    double Read(double value, int key = 0, ULONGLONG now = GetTickCount64()) {
        if (!averagePower || !std::isfinite(value)) {
            *this = {};
            return value;
        }
        if (!last || source != key || now - last > 5000) {
            start = last = now;
            source = key;
            sum = 0;
            previous = shown = value;
        }
        if (now - start >= 5000) {
            sum += previous * (start + 5000 - last);
            shown = sum / 5000;
            start += 5000;
            last = start;
            sum = 0;
        }
        sum += previous * (now - last);
        previous = value;
        last = now;
        return shown;
    }
};
PowerWindow drawAverage, flowAverage;
}

bool CheckPowerWindow() {
    const bool saved = averagePower;
    averagePower = true;
    PowerWindow window;
    const bool ok = window.Read(10, 1, 1000) == 10 &&
                    window.Read(20, 1, 2000) == 10 &&
                    window.Read(20, 1, 2000) == 10 &&
                    window.Read(30, 1, 5999) == 10 &&
                    std::abs(window.Read(30, 1, 6000) - 18.002) < .00001 &&
                    window.Read(40, 1, 11000) == 30 && window.Read(60, 2, 11001) == 60;
    averagePower = saved;
    return ok;
}

void ReloadPower(const Json& s) {
    const bool enabled = s["PowerAverage5s"].Bool(false);
    if (enabled != averagePower) {
        drawAverage = {};
        flowAverage = {};
        averagePower = enabled;
    }
    power.dockWatts = s["DockPowerWatts"].Bool(false);
    power.quickWatts = s["QuickPowerWatts"].Bool(false);
    power.quickChargeOnly = s["QuickPowerChargeOnly"].Bool(false);
    power.desktopLive = s["DesktopPowerLive"].Bool(true);
    power.desktopChargeIcon = s["DesktopChargeIcon"].Bool(false);
    power.calibration = std::clamp(int(s["PowerCalibration"].Number(0)), -300, 300);
    power.transitionMs = std::clamp(int(s["ChargeTransitionMs"].Number(1000)), 200, 2000);
}

void RunPowerWorker() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        bool doFlow = false, doSensors = false;
        {
            std::unique_lock<std::mutex> lock(gate);
            powerWake.wait(lock, [] { return stopping || flowPending || sensorsPending; });
            if (stopping) break;
            doFlow = flowPending;
            doSensors = sensorsPending;
            flowPending = sensorsPending = false;
        }
        if (doFlow) {
            double value = QueryFlow();
            std::lock_guard<std::mutex> inner(gate);
            flowCached = value;
        }
        if (doSensors) {
            WorkSpan span("power sensors");
            // SystemDraw always uses the meter when present. Keep the existing
            // NVIDIA fallback on the first sample and on every missing reading.
            const double meter = ReadMeter();
            const double gpu = meter > 0 ? -1 : ReadNvidia();
            std::lock_guard<std::mutex> inner(gate);
            meterWatts = meter;
            gpuWatts = gpu;
        }
    }
}

void EnsurePowerWorkerLocked() {
    if (!powerWorker.joinable()) powerWorker = std::thread(RunPowerWorker);
}

double BatteryFlow() {
    // The device is opened and read on a persistent worker every 3 s; the caller (the dock's thread) only takes the last value.
    bool wake = false;
    double cached = 0;
    {
        std::lock_guard<std::mutex> lock(gate);
        ULONGLONG now = GetTickCount64();
        if (!stopping && now >= flowUntil) {
            flowUntil = now + 3000;
            flowPending = true;
            EnsurePowerWorkerLocked();
            wake = true;
        }
        cached = flowCached;
    }
    if (wake) powerWake.notify_one();
    return flowAverage.Read(cached);
}

namespace {
// What the whole PC draws now: the Energy Meter sensor when there is one, else CPU load and the NVIDIA card's reading scaled
// by `maximum` (sensors read on a persistent worker every 3 s).
double SystemDraw(int maximum) {
    double composed;
    bool wake = false;
    {
        std::lock_guard<std::mutex> lock(gate);
        UpdateLoad();
        ULONGLONG now = GetTickCount64();
        if (!stopping && now >= sensorsUntil) {
            sensorsUntil = now + 3000;
            sensorsPending = true;
            EnsurePowerWorkerLocked();
            wake = true;
        }
        if (meterWatts > 0) composed = meterWatts;
        else {
            double cpu = maximum * (gpuWatts >= 0 ? .4 : .6) * (.2 + .8 * load);
            double gpu = gpuWatts >= 0 ? gpuWatts : maximum * .4 * (.15 + .85 * load * .5);
            composed = cpu + gpu;
        }
    }
    if (wake) powerWake.notify_one();
    return drawAverage.Read(composed, maximum);
}
}  // namespace

namespace {
// The dock, quick settings and the power page show one reading, taken once in each second of the clock: a panel drawn
// at the display's rate must neither count through values nor differ from the dock.
template <typename Read>
double OncePerSecond(int key, Read read) {
    static std::mutex lock;
    static std::map<int, std::pair<ULONGLONG, double>> kept;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    const ULONGLONG second = ((ULONGLONG(now.dwHighDateTime) << 32) | now.dwLowDateTime) / 10000000;
    std::lock_guard<std::mutex> hold(lock);
    auto& [at, value] = kept[key];
    if (at != second) {
        at = second;
        value = read();
    }
    return value;
}
}  // namespace

double DesktopDraw(int maximum) {
    if (maximum <= 0 || !power.desktopLive) return -1;
    return OncePerSecond(0, [&] { return std::max(0.0, std::round(SystemDraw(maximum) + power.calibration)); });
}

double LaptopDraw(bool connected, int maximum) {
    const double flow = BatteryFlow();
    // on battery the battery's own discharge is exactly what the laptop uses.
    if (!connected) return std::isnan(flow) ? -1 : std::fabs(flow);
    // on the charger: what the laptop runs on (bypass, the battery left alone when full), plus what goes into the battery.
    // Without the Energy Meter sensor this is an estimate from the load (`maximum`: DesktopPowerWatts, else 65 W).
    return OncePerSecond(1, [&] {
        const double system = SystemDraw(maximum > 0 ? maximum : 65);
        const double charging = std::isnan(flow) ? 0 : std::max(0.0, flow);
        return std::max(0.0, std::round((system + charging + power.calibration) * 10) / 10);
    });
}

void StopPower() {
    {
        std::lock_guard<std::mutex> lock(gate);
        stopping = true;
    }
    powerWake.notify_all();
    if (powerWorker.joinable()) powerWorker.join();
    std::lock_guard<std::mutex> lock(gate);
    stopping = false;
    flowPending = sensorsPending = false;
}

std::wstring PowerText(double watts) {
    wchar_t text[32];
    watts = std::fabs(watts);
    if (watts < 10) swprintf(text, 32, L"%.1f W", watts);
    else swprintf(text, 32, L"%d W", int(std::lround(watts)));
    std::wstring value = text;
    if (watts < 10 && value.size() > 4 && value.compare(value.size() - 4, 4, L".0 W") == 0) value = value.substr(0, value.size() - 4) + L" W";
    return value;
}

int QuickMode() { return !power.quickWatts ? 0 : power.quickChargeOnly ? 2 : 1; }

void QuickNext() {
    int next = (QuickMode() + 1) % 3;
    power.quickWatts = next != 0;
    power.quickChargeOnly = next == 2;
    data::EditPreferences([next](Json& data) {
        data.Set("QuickPowerWatts", Json::Of(next != 0));
        data.Set("QuickPowerChargeOnly", Json::Of(next == 2));
    });
}

const wchar_t* QuickLabel() {
    int mode = QuickMode();
    return mode == 0 ? L"%" : mode == 1 ? L"W" : L"⚡W";
}

bool QuickShowsWatts(bool connected) {
    int mode = QuickMode();
    return mode == 1 || (mode == 2 && connected);
}

}  // namespace otb::custom
