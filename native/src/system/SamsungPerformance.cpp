#include "system/SamsungPerformance.h"

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <atomic>
#include <mutex>

#include "core/Json.h"
#include "core/Log.h"
#include "core/RustFeatures.h"

namespace otb {

namespace {

const wchar_t* kKey = L"SOFTWARE\\Samsung\\SamsungSettings\\ModulePerformance";
const wchar_t* kPipe = L"\\\\.\\pipe\\{9187E7E8-51A8-473D-A0D5-ED2B2E7D0770}_SamsungSystemSupportEngine";
const samsung::Mode kAll[] = {{0, L"조용함"}, {1, L"저소음"}, {2, L"최적화"}, {3, L"고성능"}};

std::mutex cacheGate, requestGate;
std::vector<samsung::Mode> previousModes;
std::atomic<samsung::Access> access{samsung::Access::Unknown};
ULONGLONG checkedAt = 0;

std::wstring ReadString(HKEY key, const wchar_t* name) {
    wchar_t buffer[512] = L"";
    DWORD size = sizeof(buffer), type = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buffer), &size) != ERROR_SUCCESS) return L"";
    if (type == REG_DWORD) return std::to_wstring(*reinterpret_cast<DWORD*>(buffer));
    if (type != REG_SZ && type != REG_EXPAND_SZ) return L"";
    return std::wstring(buffer, wcsnlen(buffer, 511));
}

int ReadNumber(HKEY key, const wchar_t* name, int fallback) {
    std::wstring text = ReadString(key, name);
    if (text.empty()) return fallback;
    try {
        return std::stoi(text);
    } catch (...) {
        return fallback;
    }
}

std::string Utf8(const std::wstring& text) {
    int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), result.data(), length, nullptr, nullptr);
    return result;
}

// OEM value 6 is high performance with maximum fan, not a fifth mode.
void ApplyCurrent(samsung::State& state, int value, int fan) {
    state.selected = value == 6 ? 3 : value;
    bool known = false;
    for (const auto& mode : state.modes) known |= mode.id == state.selected;
    if (!known) state.selected = -1;
    state.maximumFan = state.selected == 3 ? (value == 6 ? 1 : fan) : -1;
}

// The service's reply: refused clients, then the echoed module/action/key, then its output.
bool Response(const std::wstring& json, int action, const std::wstring& key, std::wstring& output, bool& denied) {
    denied = json.find(L"No Verify Client") != std::wstring::npos || json.find(L"Digital Sign") != std::wstring::npos;
    if (denied || json.empty() || json.size() > 8192) return false;
    Json reply = Json::Parse(Utf8(json));
    if (reply["ModuleName"].String() != L"ModulePerformance" || int(reply["Action"].Number(-1)) != action || reply["Key"].String() != key) return false;
    output = reply["Output"].String();
    return true;
}

static void DecodePerformanceReply(int& action, const std::wstring& key, const std::wstring& input, std::wstring& output,
    HANDLE& pipe, auto& result, auto& server) {
    // Process.GetProcessById(pid).ProcessName: the service runs as SYSTEM, so its name comes from a process snapshot
    // (opening it to read the path is refused).
    bool genuine = false;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{sizeof(entry)};
        for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
            if (entry.th32ProcessID == server) {
                genuine = _wcsicmp(entry.szExeFile, L"SamsungSystemSupportEngine.exe") == 0;
                break;
            }
        CloseHandle(snapshot);
    }
    if (genuine) {
        std::wstring request = L"{\"ModuleName\":\"ModulePerformance\",\"Action\":" + std::to_wstring(action) + L",\"Key\":\"" + key + L"\",\"Input\":\"" + input +
                               L"\",\"Output\":\"\"}";
        DWORD written = 0;
        if (WriteFile(pipe, request.data(), DWORD(request.size() * sizeof(wchar_t)), &written, nullptr)) {
            std::wstring reply;
            wchar_t buffer[1024];
            DWORD read = 0;
            for (;;) {
                BOOL done = ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr);
                reply.append(buffer, read / sizeof(wchar_t));
                if (done || GetLastError() != ERROR_MORE_DATA || reply.size() > 8192) break;
            }
            while (!reply.empty() && reply.back() == L'\0') reply.pop_back();
            bool denied = false;
            if (Response(reply, action, key, output, denied)) result = samsung::Access::Ready;
            else if (denied) result = samsung::Access::Denied;
        }
    }
}

// One request on the Samsung pipe, after checking that the server is SamsungSystemSupportEngine.
samsung::Access Exchange(int action, const std::wstring& key, const std::wstring& input, std::wstring& output) {
    if (!WaitNamedPipeW(kPipe, 700)) return samsung::Access::Unavailable;
    HANDLE pipe = CreateFileW(kPipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return samsung::Access::Unavailable;
    samsung::Access result = samsung::Access::Unavailable;
    DWORD mode = PIPE_READMODE_MESSAGE;
    ULONG server = 0;
    SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);
    if (GetNamedPipeServerProcessId(pipe, &server)) {
        DecodePerformanceReply(action, key, input, output, pipe, result, server);
    }
    CloseHandle(pipe);
    return result;
}

}  // namespace

samsung::State samsung::Read(bool installed) {
    if (probe) return *probe;
    State state;
    if (!installed) return state;
    const OtbProtect protect = otb_protect_read();
    state.protection = {protect.supported, protect.on, protect.adjustable, protect.limit};
    bool supported = false;
    std::wstring list;
    int selected = -1, fan = -1;
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kKey, 0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS) {
        supported = ReadNumber(key, L"Support", 0) == 1;
        list = ReadString(key, L"ModeList");
        selected = ReadNumber(key, L"Value", -1);
        int flag = ReadNumber(key, L"FanMaxMode", -1);
        if (flag == 0 || flag == 1) fan = flag;
        RegCloseKey(key);
    }
    if (supported) {
        // ModeList is a JSON array of the ids as strings.
        Json ids = Json::Parse(Utf8(list));
        for (const auto& mode : kAll)
            for (const auto& id : ids.Items())
                if (id.String() == std::to_wstring(mode.id)) state.modes.push_back(mode);
        state.available = !state.modes.empty();
        ApplyCurrent(state, selected, fan);
    }
    std::lock_guard<std::mutex> lock(cacheGate);
    if (state.modes.empty() && !previousModes.empty()) {
        state.modes = previousModes;
        state.available = state.stale = true;
        ApplyCurrent(state, selected, fan);
        state.error = L"삼성 모드 정보를 다시 확인하는 중입니다.";
    } else if (state.available) {
        previousModes = state.modes;
    }
    return state;
}

samsung::Access samsung::Probe(bool force) {
    std::lock_guard<std::mutex> lock(requestGate);
    if (!force && access != Access::Unknown && GetTickCount64() - checkedAt < 120000) return access;
    checkedAt = GetTickCount64();
    std::wstring output;
    Access result = Exchange(1, L"Support", L"", output);
    if (result == Access::Ready && !(output == L"1" || _wcsicmp(output.c_str(), L"true") == 0)) result = Access::Unavailable;
    access = result;
    return result;
}

samsung::Access samsung::CurrentAccess() { return access; }

std::wstring samsung::AccessMessage() {
    switch (access.load()) {
    case Access::Denied:
    case Access::Unavailable:
        return L"모드를 누르면 삼성 설정을 통해 바꿉니다. 몇 초 걸릴 수 있습니다.";
    case Access::Unknown:
        return L"삼성 성능 모드 연결을 확인하는 중…";
    default:
        return L"삼성 성능 모드를 이 화면에서 변경할 수 있습니다.";
    }
}

// Samsung Settings makes the change on its own page.
static std::wstring OnItsPage(int what, int value) {
    const int result = otb_samsung_apply(what, value);
    Log("samsung", "change " + std::to_string(what) + " to " + std::to_string(value) + ": " + std::to_string(result));
    switch (result) {
    case 0: return L"";
    case 1: return L"삼성 설정을 열지 못했습니다.";
    case 2: return L"삼성 설정에서 이 항목을 찾지 못했습니다. 삼성 설정에서 직접 바꿔 주세요.";
    case 3: return L"삼성 설정이 변경을 적용했는지 확인하지 못했습니다. 현재 설정을 유지합니다.";
    default: return L"이 기기에서 지원하지 않는 설정입니다.";
    }
}

std::wstring samsung::SetProtection(bool on) {
    if (!probe) return OnItsPage(1, on);
    probe->protection.on = on;
    return L"";
}

std::wstring samsung::SetLimit(int percent) {
    if (!probe) return OnItsPage(2, percent);
    probe->protection.limit = percent;
    return L"";
}

std::wstring samsung::Set(int value) {
    if (probe) {
        probe->selected = value;
        return L"";
    }
    State before = Read(true);
    bool supported = false;
    for (const auto& mode : before.modes) supported |= mode.id == value;
    if (!before.available || !supported || value < 0 || value > 3) return L"이 기기에서 지원하지 않는 삼성 성능 모드입니다.";
    if (before.selected == value) return L"";
    if (Probe(false) != Access::Ready) return OnItsPage(0, value);
    std::wstring output;
    {
        std::lock_guard<std::mutex> lock(requestGate);
        Exchange(2, L"Value", std::to_wstring(value), output);
    }
    for (int waited = 0; waited < 2000; waited += 100) {
        HKEY key;
        int current = -1;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kKey, 0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS) {
            current = ReadNumber(key, L"Value", -1);
            RegCloseKey(key);
        }
        if (current == value || (value == 3 && current == 6)) return L"";
        Sleep(100);
    }
    return L"삼성 서비스가 선택한 모드의 적용을 확인하지 못했습니다. 현재 모드를 유지합니다.";
}

void samsung::Open() { ShellExecuteW(nullptr, L"open", L"samsungsettings15:-Go-PerformanceMode", nullptr, nullptr, SW_SHOWNORMAL); }

}  // namespace otb
