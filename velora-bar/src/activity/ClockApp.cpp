#include "activity/ClockApp.h"

#include <shellapi.h>
#include "ui/MediaCard.h"

#include <algorithm>
#include <cstdint>

#include <cstring>
#include <map>
#include <vector>

namespace otb {
namespace clock_app {
namespace {

// An ApplicationDataCompositeValue as the hive keeps it: entries of [size][property type][name length][name][value],
// each padded to 8 bytes. Only the whole numbers are wanted here.
constexpr DWORD kComposite = 0x5f5e10d;
constexpr uint32_t kInt32 = 4, kUInt32 = 5, kInt64 = 6, kBoolean = 11;

std::map<std::wstring, long long> Numbers(const BYTE* data, size_t size) {
    std::map<std::wstring, long long> numbers;
    size_t at = 0;
    while (at + 12 <= size) {
        uint32_t length, type, letters;
        memcpy(&length, data + at, 4);
        memcpy(&type, data + at + 4, 4);
        memcpy(&letters, data + at + 8, 4);
        if (length < 16 || length > size - at || letters > 200) break;
        size_t value = 12 + (size_t(letters) + 1) * 2;
        size_t width = type == kInt64 ? 8 : type == kInt32 || type == kUInt32 ? 4 : type == kBoolean ? 1 : 0;
        if (width && value + width <= length) {
            std::wstring name(letters, L'\0');
            memcpy(&name[0], data + at + 12, size_t(letters) * 2);
            long long number = 0;
            if (width == 8) {
                memcpy(&number, data + at + value, 8);
            } else if (width == 1) {
                number = data[at + value] != 0;
            } else {
                int32_t small = 0;
                memcpy(&small, data + at + value, 4);
                number = small;
            }
            numbers[name] = number;
        }
        at += (size_t(length) + 7) & ~size_t(7);
    }
    return numbers;
}

std::wstring Label(const BYTE* data, size_t size) {
    for (size_t at = 0; at + 12 <= size;) {
        uint32_t length = 0, type = 0, letters = 0;
        memcpy(&length, data + at, 4);
        memcpy(&type, data + at + 4, 4);
        memcpy(&letters, data + at + 8, 4);
        if (length < 16 || length > size - at || letters > 200) break;
        const size_t value = 12 + (size_t(letters) + 1) * 2;
        if (type == 12 && value <= length && !((length - value) & 1)) {
            const std::wstring name(reinterpret_cast<const wchar_t*>(data + at + 12), letters);
            if (name == L"Name") {
                std::wstring text(reinterpret_cast<const wchar_t*>(data + at + value), (length - value) / 2);
                while (!text.empty() && text.back() == 0) text.pop_back();
                return text;
            }
        }
        at += (size_t(length) + 7) & ~size_t(7);
    }
    return {};
}

template <typename Each>
void Values(HKEY root, const wchar_t* path, Each each) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, path, 0, KEY_READ, &key) != ERROR_SUCCESS) return;
    std::vector<BYTE> data(4096);
    for (DWORD index = 0; index < 64; ++index) {
        wchar_t name[256];
        DWORD length = 256, type = 0, size = DWORD(data.size());
        LSTATUS status = RegEnumValueW(key, index, name, &length, nullptr, &type, data.data(), &size);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status == ERROR_SUCCESS && type == kComposite) each(Numbers(data.data(), size), std::wstring(name, length), Label(data.data(), size));
    }
    RegCloseKey(key);
}

long long Now() {
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    return (long long)(time.dwHighDateTime) << 32 | time.dwLowDateTime;
}

void Entry(std::vector<BYTE>& data, const wchar_t* name, uint32_t type, long long value) {
    size_t letters = wcslen(name), width = type == kInt64 ? 8 : type == kBoolean ? 1 : 4;
    uint32_t head[3] = {uint32_t(12 + (letters + 1) * 2 + width), type, uint32_t(letters)};
    size_t at = data.size();
    data.resize(at + ((size_t(head[0]) + 7) & ~size_t(7)));
    memcpy(&data[at], head, 12);
    memcpy(&data[at + 12], name, letters * 2);
    memcpy(&data[at + 12 + (letters + 1) * 2], &value, width);
}

}  // namespace

std::wstring File() {
    wchar_t value[32768];
    DWORD length = GetEnvironmentVariableW(L"ONETASKBAR_CLOCK_FILE", value, 32768);
    if (length > 0 && length < 32768) return std::wstring(value, length);
    if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return std::wstring();
    length = GetEnvironmentVariableW(L"LOCALAPPDATA", value, 32768);
    if (!length || length >= 32768) return std::wstring();
    return std::wstring(value, length) + L"\\Packages\\Microsoft.WindowsAlarms_8wekyb3d8bbwe\\Settings\\settings.dat";
}

static void ReadTimerState(auto& next, auto& now, auto& soonest, auto& numbers, const std::wstring& id,
    const std::wstring& label) {
    auto get = [&](const wchar_t* name) {
        auto found = numbers.find(name);
        return found == numbers.end() ? 0ll : found->second;
    };
    long long duration = get(L"Duration"), start = get(L"StartTime"), remaining = get(L"RemainingTime");
    if (duration <= 0) return;
    bool running = start > 0;
    // Reset timers hold nothing left over; run-out ones are the Clock app's to announce.
    if (!running && (remaining <= 0 || remaining >= duration)) return;
    long long left = (remaining > 0 ? remaining : duration) - (running ? now - start : 0);
    if (left <= 0) return;
    // The running one that ends first; a paused one only while none runs.
    if (next.timer && (running < next.timerRunning || (running == next.timerRunning && left >= soonest))) return;
    next.timer = true;
    next.timerId = id;
    next.timerName = label;
    next.timerRunning = running;
    next.duration = duration;
    next.remaining = remaining;
    next.timerStart = start;
    soonest = left;
}

bool Read(const std::wstring& file, State& state) {
    // RegLoadAppKey would make an empty hive where there is none.
    if (file.empty() || GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    HKEY root = nullptr;
    if (RegLoadAppKeyW(file.c_str(), &root, KEY_READ, 0, 0) != ERROR_SUCCESS) return false;
    State next;
    next.alarmsRead = true;
    Values(root, L"LocalState\\Alarms", [&](const std::map<std::wstring, long long>& values, const std::wstring&, const std::wstring& label) {
        const auto enabled=values.find(L"IsEnabled"), hour=values.find(L"Hour"), minute=values.find(L"Minute");
        if (enabled==values.end() || enabled->second!=1 || hour==values.end() || minute==values.end() ||
            hour->second<0 || hour->second>23 || minute->second<0 || minute->second>59) return;
        next.enabledAlarms.push_back({int(hour->second),int(minute->second),label});
    });
    std::sort(next.enabledAlarms.begin(),next.enabledAlarms.end(),[](const Alarm& a,const Alarm& b){
        if(a.hour!=b.hour)return a.hour<b.hour;
        if(a.minute!=b.minute)return a.minute<b.minute;
        return a.name<b.name;
    });
    long long soonest = 0, now = Now();
    Values(root, L"LocalState\\Timers", [&](const std::map<std::wstring, long long>& numbers, const std::wstring& id, const std::wstring& label) {
        ReadTimerState(next, now, soonest, numbers, id, label);
    });
    Values(root, L"LocalState\\Stopwatch", [&](const std::map<std::wstring, long long>& numbers, const std::wstring&, const std::wstring&) {
        auto get = [&](const wchar_t* name) {
            auto found = numbers.find(name);
            return found == numbers.end() ? 0ll : found->second;
        };
        long long elapsed = get(L"ElapsedTime"), start = get(L"StartTime");
        if (start <= 0 && elapsed <= 0) return;
        next.watch = true;
        next.watchRunning = start > 0;
        next.elapsed = elapsed;
        next.watchStart = start;
    });
    RegCloseKey(root);
    state = next;
    return true;
}

void Open() { MediaCard::OpenApp(L"Microsoft.WindowsAlarms_8wekyb3d8bbwe!App"); }

bool WriteSample(const std::wstring& file, const State& state) {
    if (file.find(L"WindowsAlarms") != std::wstring::npos) return false;
    HKEY root = nullptr;
    if (RegLoadAppKeyW(file.c_str(), &root, KEY_ALL_ACCESS, 0, 0) != ERROR_SUCCESS) return false;
    bool written = true;
    auto put = [&](const wchar_t* path, const wchar_t* name, const std::vector<BYTE>* data) {
        HKEY key = nullptr;
        if (RegCreateKeyExW(root, path, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr) != ERROR_SUCCESS) {
            written = false;
            return;
        }
        if (data) written = RegSetValueExW(key, name, 0, kComposite, data->data(), DWORD(data->size())) == ERROR_SUCCESS && written;
        else RegDeleteValueW(key, name);
        RegCloseKey(key);
    };
    std::vector<BYTE> timer, watch;
    Entry(timer, L"Version", kUInt32, 1);
    Entry(timer, L"Duration", kInt64, state.duration);
    Entry(timer, L"StartTime", kInt64, state.timerStart);
    Entry(timer, L"RemainingTime", kInt64, state.remaining);
    Entry(watch, L"Version", kUInt32, 1);
    Entry(watch, L"ElapsedTime", kInt64, state.elapsed);
    Entry(watch, L"StartTime", kInt64, state.watchStart);
    put(L"LocalState\\Timers", L"sample", state.timer ? &timer : nullptr);
    put(L"LocalState\\Stopwatch", L"sample", state.watch ? &watch : nullptr);
    std::vector<BYTE> enabled, disabled;
    const auto alarm=[&](std::vector<BYTE>& data,int hour,int minute,bool on){
        Entry(data,L"Hour",kInt32,hour);Entry(data,L"Minute",kInt32,minute);Entry(data,L"IsEnabled",kBoolean,on);
    };
    if(!state.enabledAlarms.empty())alarm(enabled,state.enabledAlarms.front().hour,state.enabledAlarms.front().minute,true);
    alarm(disabled,6,0,false);
    put(L"LocalState\\Alarms",L"sample-enabled",enabled.empty()?nullptr:&enabled);
    put(L"LocalState\\Alarms",L"sample-disabled",&disabled);
    RegCloseKey(root);
    return written;
}

}  // namespace clock_app
}  // namespace otb
