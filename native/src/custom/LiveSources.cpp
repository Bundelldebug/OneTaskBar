#include "custom/LiveSources.h"
#include "custom/PhoneCalls.h"
#include "custom/WorkActivities.h"
#include "custom/SamsungActivities.h"
#include "custom/BixbyActivities.h"
#include "custom/PrismOverride.h"
#include "ui/MediaCard.h"

#include "shell/DataStore.h"
#include "shell/AppWindows.h"
#include "shell/WindowTable.h"
#include "ui/Loc.h"

#include <windows.h>
#include <powrprof.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <uiautomation.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <functional>
#include <memory>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include "core/Background.h"
#include "core/Com.h"
#include "system/AutomationClient.h"
#include "system/CaptureDevices.h"
#include "core/Json.h"
#include "core/RustFeatures.h"
#include "core/Log.h"
#include "core/WorkProfile.h"
#include "system/DeviceLevels.h"
#include "system/DoNotDisturb.h"
#include "system/Sqlite.h"

namespace otb {

std::wstring LegacyDataFolder();

namespace custom {
namespace {

using activity::Item;
using activity::Kind;

// --- shared state ---

std::mutex gate;
std::condition_variable wake;
std::thread worker;
bool stopping = false, started = false;
std::vector<Item> current;                 // what LiveItems gives, in Kind order
std::map<Kind, std::wstring> dismissed;    // kind → the key that was put away
std::map<std::wstring, double> appProgress;  // program → 0..1
std::map<std::wstring, bool> appAlerts;     // app id → its Windows taskbar button carries a badge
std::atomic<ULONGLONG> claudeSignal{0};     // when Claude last flashed its window or sent a notification
std::function<void()> quietSwitch;            // turns do not disturb off
std::atomic<bool> discordMuted{false}, discordDeafened{false}, micMuted{false};
// the charger's and the Bluetooth device's items kept; when one was let go (its moment starts again then).
std::atomic<bool> keepCharge{false}, keepBuds{false};
std::atomic<ULONGLONG> letChargeGo{0}, letBudsGo{0};
// the test items closed (a bit per kind) — they no longer count, and raising the count brings them back.
std::atomic<unsigned> dummyGone{0};
ULONGLONG focusStart = 0, focusLength = 0;  // GetTickCount64 and milliseconds; 0 when none

std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}

std::string Utf8(const std::wstring& text) {
    int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size_t(std::max(0, length)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), result.data(), length, nullptr, nullptr);
    return result;
}

std::wstring Wide(const char* text) {
    if (!text) return L"";
    int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    std::wstring result(size_t(std::max(0, length - 1)), L'\0');
    if (length > 1) MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), length);
    return result;
}

// words in the chosen language (loc::Say), with a number in place of %d.
std::wstring Count(long long n, const wchar_t* ko, const wchar_t* en, const wchar_t* ja, const wchar_t* zh) {
    std::wstring text = loc::Say(ko, en, ja, zh);
    size_t at = text.find(L"%d");
    if (at != std::wstring::npos) text.replace(at, 2, std::to_wstring(n));
    return text;
}
// The seconds were read at `now`; from there the item counts on by itself.
void CountUp(Item& item, ULONGLONG now, std::wstring (*wording)(double)) {
    item.counts = 1;
    item.measured = now;
    item.wording = wording;
    item.detail = wording(item.seconds);
}
std::wstring Left(const std::wstring& time) {
    std::wstring text = loc::Say(L"%t 남음", L"%t left", L"残り %t", L"剩余 %t");
    text.replace(text.find(L"%t"), 2, time);
    return text;
}
std::wstring UntilFull(long long minutes) {
    std::wstring hours = minutes >= 60 ? Count(minutes / 60, L"%d시간 ", L"%d h ", L"%d 時間 ", L"%d 小时 ") : L"";
    std::wstring span = hours + Count(minutes % 60, L"%d분", L"%d min", L"%d 分", L"%d 分钟");
    std::wstring text = loc::Say(L"완충까지 %t", L"Full in %t", L"満充電まで %t", L"%t 后充满");
    text.replace(text.find(L"%t"), 2, span);
    return text;
}
// a pair of earbuds and its case, short (L · R · the case in the chosen language); -1 leaves one out.
std::wstring BudsLevels(int left, int right, int box) {
    std::wstring text;
    auto add = [&](const std::wstring& label, int level) {
        if (level < 0) return;
        if (!text.empty()) text += L" · ";
        text += label + L" " + std::to_wstring(level) + L"%";
    };
    add(L"L", left);
    add(L"R", right);
    add(loc::Say(L"케이스", L"Case", L"ケース", L"充电盒"), box);
    return text;
}

std::wstring Clock(double seconds) {
    long long whole = (long long)std::max(0.0, seconds);
    wchar_t text[32];
    if (whole >= 3600) swprintf(text, 32, L"%lld:%02lld:%02lld", whole / 3600, whole / 60 % 60, whole % 60);
    else swprintf(text, 32, L"%02lld:%02lld", whole / 60, whole % 60);
    return text;
}

std::wstring Bytes(double value) {
    wchar_t text[32];
    if (value >= 1073741824.0) swprintf(text, 32, L"%.1fGB", value / 1073741824.0);
    else if (value >= 1048576.0) swprintf(text, 32, L"%.1fMB", value / 1048576.0);
    else swprintf(text, 32, L"%.0fKB", value / 1024.0);
    return text;
}

std::wstring Leaf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring Stem(const std::wstring& path) {
    std::wstring leaf = Leaf(path);
    size_t dot = leaf.find_last_of(L'.');
    return dot == std::wstring::npos ? leaf : leaf.substr(0, dot);
}

std::wstring LocalAppData() {
    PWSTR local = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) path = local;
    CoTaskMemFree(local);
    return path;
}

long long FileSize(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return -1;
    return ((long long)(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

// where a running program of this file name lives (for its icon); empty when none runs.
std::wstring ProcessPath(const wchar_t* leaf) {
    static std::map<std::wstring, std::wstring> known;
    auto found = known.find(leaf);
    if (found != known.end() && GetFileAttributesW(found->second.c_str()) != INVALID_FILE_ATTRIBUTES) return found->second;
    struct Look {
        const wchar_t* leaf;
        std::wstring path;
    } look{leaf};
    EnumWindows([](HWND window, LPARAM data) {
        auto* into = reinterpret_cast<Look*>(data);
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle) return TRUE;
        wchar_t image[MAX_PATH] = L"";
        DWORD size = MAX_PATH;
        bool match = QueryFullProcessImageNameW(handle, 0, image, &size) && _wcsicmp(Leaf(image).c_str(), into->leaf) == 0;
        CloseHandle(handle);
        if (!match) return TRUE;
        into->path = image;
        return FALSE;
    }, LPARAM(&look));
    if (!look.path.empty()) known[leaf] = look.path;
    return look.path;
}

// --- the microphone and camera (CapabilityAccessManager's own record of who uses them now) ---

struct Use {
    std::wstring app;         // the exe path or package name
    ULONGLONG since = 0;      // FILETIME ticks
};

bool IsSystemNoiseProcess(const std::wstring& app) {
    const std::wstring lower = Lower(app);
    for (const wchar_t* noisy : {L"svchost.exe", L"audiodg.exe", L"onetaskbar", L"searchhost.exe",
                                 L"shellexperiencehost.exe", L"widgetservice.exe", L"textinputhost.exe",
                                 L"runtimebroker.exe", L"systemsettings.exe", L"lockapp.exe", L"nvcontainer.exe"}) {
        if (lower.find(noisy) != std::wstring::npos) return true;
    }
    return false;
}

// What Windows tells the changes of is read again this often all the same.
constexpr ULONGLONG kReadAnyway = 60000;

void ReadInUse(const wchar_t* capability, std::vector<Use>& found) {
    FILETIME nowFt{};
    GetSystemTimeAsFileTime(&nowFt);
    const ULONGLONG nowTicks = (ULONGLONG(nowFt.dwHighDateTime) << 32) | nowFt.dwLowDateTime;
    std::wstring root = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\") + capability;
    auto look = [&](HKEY parent, const std::wstring& path, bool exePaths) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(parent, path.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) return;
        for (DWORD index = 0; index < 512; ++index) {
            wchar_t name[512];
            DWORD length = 512;
            if (RegEnumKeyExW(key, index, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            if (!exePaths && _wcsicmp(name, L"NonPackaged") == 0) continue;
            // Check Stop first: almost every subkey is already stopped, avoiding the second registry lookup.
            ULONGLONG stop = 0, start = 0;
            DWORD size = sizeof(stop);
            if (RegGetValueW(key, name, L"LastUsedTimeStop", RRF_RT_REG_QWORD, nullptr, &stop, &size) != ERROR_SUCCESS || stop != 0)
                continue;
            size = sizeof(start);
            RegGetValueW(key, name, L"LastUsedTimeStart", RRF_RT_REG_QWORD, nullptr, &start, &size);
            if (!start) continue;
            std::wstring app = name;
            if (exePaths) std::replace(app.begin(), app.end(), L'#', L'\\');
            // Filter out background system processes and stale (>12h) orphaned Windows consent records.
            if (IsSystemNoiseProcess(app)) continue;
            if (nowTicks > start && double(nowTicks - start) / 1e7 > 12.0 * 3600.0) continue;
            found.push_back(Use{app, start});
        }
        RegCloseKey(key);
    };
    look(HKEY_CURRENT_USER, root, false);
    look(HKEY_CURRENT_USER, root + L"\\NonPackaged", true);
}

// The record is read again when Windows says it was written, while something is in use (an old record runs out), and
// once a minute.
void InUse(const wchar_t* capability, std::vector<Use>& found) {
    struct Known {
        explicit Known(const std::wstring& path) : watch(path) {}
        rust::KeyWatch watch;
        std::vector<Use> uses;
        ULONGLONG read = 0;
    };
    // Never let go: the watch lasts as long as the worker.
    static auto& all = *new std::map<std::wstring, std::unique_ptr<Known>>();
    auto& known = all[capability];
    if (!known) known = std::make_unique<Known>(std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\") + capability);
    if (known->watch.Changed() || !known->uses.empty() || GetTickCount64() - known->read >= kReadAnyway) {
        known->uses.clear();
        known->read = GetTickCount64();
        ReadInUse(capability, known->uses);
    }
    found.insert(found.end(), known->uses.begin(), known->uses.end());
}

std::wstring AppName(const std::wstring& app) {
    std::wstring name = app.find(L'\\') != std::wstring::npos ? Stem(app) : app.substr(0, app.find(L'_'));
    size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && app.find(L'\\') == std::wstring::npos) name = name.substr(dot + 1);
    std::wstring lower = Lower(name);
    if (lower == L"discord") return L"디스코드";
    if (lower == L"kakaotalk") return L"카카오톡";
    if (lower == L"whale") return L"웨일";
    if (lower == L"chrome") return L"크롬";
    if (lower == L"msedge") return L"엣지";
    if (lower == L"zoom") return L"Zoom";
    if (lower == L"ms-teams" || lower == L"msteams") return L"Teams";
    return name;
}

double SinceFiletime(ULONGLONG start) {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    ULONGLONG ticks = (ULONGLONG(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    return ticks > start ? double(ticks - start) / 1e7 : 0;
}

static void InspectCaptureSession(auto& found, auto& firstSeen, auto& now, auto& sessions, int& sessionCount) {
    for (int j = 0; j < sessionCount && j < 64; ++j) {
        Com<IAudioSessionControl> control;
        Com<IAudioSessionControl2> control2;
        if (FAILED(sessions->GetSession(j, control.Put())) || FAILED(control->QueryInterface(__uuidof(IAudioSessionControl2), control2.PutVoid())))
            continue;
        AudioSessionState state = AudioSessionStateInactive;
        DWORD process = 0;
        if (FAILED(control2->GetState(&state)) || state != AudioSessionStateActive || FAILED(control2->GetProcessId(&process)) || !process) continue;
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle) continue;
        wchar_t image[MAX_PATH] = L"";
        DWORD size = MAX_PATH;
        bool named = QueryFullProcessImageNameW(handle, 0, image, &size) != FALSE;
        CloseHandle(handle);
        if (!named) continue;
        std::wstring path = image;
        if (IsSystemNoiseProcess(path)) continue;
        std::wstring leaf = Lower(Leaf(path));
        if (now.count(leaf)) continue;
        now.insert(leaf);
        bool known = std::any_of(found.begin(), found.end(), [&](const Use& use) { return Lower(Leaf(use.app)) == leaf; });
        FILETIME stamp{};
        GetSystemTimeAsFileTime(&stamp);
        ULONGLONG ticks = (ULONGLONG(stamp.dwHighDateTime) << 32) | stamp.dwLowDateTime;
        ULONGLONG& first = firstSeen[leaf];
        if (!first) first = ticks;
        if (!known) found.push_back(Use{path, first});
    }
}

// the programs recording sound right now, from the audio devices themselves (an active capture session
// on any recording device) — the consent record above is not always written (Discord's voice was not, here). A
// program first seen recording is given the time it was first seen.
void Capturing(std::vector<Use>& found, CaptureDevices& devices) {
    static std::map<std::wstring, ULONGLONG> firstSeen;
    std::set<std::wstring> now;
    for (auto& sessions : devices.Sessions()) {
        int sessionCount = 0;
        sessions->GetCount(&sessionCount);
        InspectCaptureSession(found, firstSeen, now, sessions, sessionCount);
    }
    for (auto it = firstSeen.begin(); it != firstSeen.end();) it = now.count(it->first) ? std::next(it) : firstSeen.erase(it);
}

// --- downloads: the Chromium browsers' History database (rows still in progress) and the file being written ---

struct Download {
    std::wstring name, path, browser;
    long long received = 0, total = 0;
};

static std::vector<Download> ReadDownloadEntry(auto& found) {
    // A download the browser has not written down yet: a .crdownload being written in Downloads.
    static std::wstring folder;
    if (folder.empty()) {
        PWSTR downloads = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &downloads)) && downloads) {
            folder = downloads;
            CoTaskMemFree(downloads);
        }
    }
    // Without such a file at the last look there is none until Windows says a name in the folder changed.
    static auto& names = *new rust::FolderWatch(folder);  // lasts as long as the worker
    static bool any = false;
    static ULONGLONG listed = 0;
    const bool changed = names.Changed();
    if (!folder.empty() && (changed || any || GetTickCount64() - listed >= kReadAnyway)) {
        any = false;
        listed = GetTickCount64();
        WIN32_FIND_DATAW entry{};
        HANDLE search = FindFirstFileW((folder + L"\\*.crdownload").c_str(), &entry);
        if (search != INVALID_HANDLE_VALUE) {
            any = true;
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            ULONGLONG ticks = (ULONGLONG(now.dwHighDateTime) << 32) | now.dwLowDateTime;
            do {
                std::wstring path = folder + L"\\" + entry.cFileName;
                ULONGLONG written = (ULONGLONG(entry.ftLastWriteTime.dwHighDateTime) << 32) | entry.ftLastWriteTime.dwLowDateTime;
                if (ticks > written && ticks - written > 30ULL * 10000000ULL) continue;
                bool known = std::any_of(found.begin(), found.end(), [&](const Download& item) { return _wcsicmp(item.path.c_str(), path.c_str()) == 0; });
                if (known) continue;
                Download item;
                item.path = path;
                item.name = std::wstring(entry.cFileName).substr(0, wcslen(entry.cFileName) - 11);
                item.received = ((long long)(entry.nFileSizeHigh) << 32) | entry.nFileSizeLow;
                // whose it is, for its icon — a .crdownload is a Chromium browser's: the first running.
                for (const wchar_t* browser : {L"whale.exe", L"chrome.exe", L"msedge.exe", L"SamsungInternet.exe", L"brave.exe"})
                    if (!ProcessPath(browser).empty()) {
                        item.browser = browser;
                        break;
                    }
                found.push_back(item);
            } while (FindNextFileW(search, &entry));
            FindClose(search);
        }
    }
    return found;
}

// What the browser has written down about a download that is not finished.
struct DownloadRow {
    std::wstring path, target;
    long long total = 0;
    bool interrupted = false;
};

static std::vector<DownloadRow> ReadDownloadRows(auto& sql, auto& statement) {
    std::vector<DownloadRow> rows;
    while (sql.step(statement) == 100) {
        const char* total = reinterpret_cast<const char*>(sql.columnText(statement, 2));
        const char* state = reinterpret_cast<const char*>(sql.columnText(statement, 3));
        rows.push_back({Wide(reinterpret_cast<const char*>(sql.columnText(statement, 0))), Wide(reinterpret_cast<const char*>(sql.columnText(statement, 1))),
                        total ? _atoi64(total) : 0, state && state[0] == '2'});
    }
    return rows;
}

// The rows whose file is being written now.
static void AddRunningDownloads(std::vector<Download>& found, const std::vector<DownloadRow>& rows, const wchar_t* browser) {
    for (const DownloadRow& row : rows) {
        Download item;
        item.path = row.path;
        item.total = row.total;
        item.received = item.path.empty() ? -1 : FileSize(item.path);
        if (item.received < 0) continue;  // a row left from an earlier run
        // a download that was paused or broke off is written down as interrupted (2), and stays
        // so for a while after it goes on again: such a row counts while its file is still being written.
        if (row.interrupted) {
            WIN32_FILE_ATTRIBUTE_DATA data{};
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            if (!GetFileAttributesExW(item.path.c_str(), GetFileExInfoStandard, &data)) continue;
            ULONGLONG written = (ULONGLONG(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
            ULONGLONG ticks = (ULONGLONG(now.dwHighDateTime) << 32) | now.dwLowDateTime;
            if (ticks > written && ticks - written > 20ULL * 10000000ULL) continue;
        }
        item.name = Leaf(row.target.empty() ? item.path : row.target);
        item.browser = browser;
        found.push_back(item);
    }
}

std::vector<Download> BrowserDownloads() {
    WorkSpan span("downloads");
    std::vector<Download> found;
    Sqlite& sql = Sqlite::Library();
    if (!sql.ready) return found;
    std::wstring local = LocalAppData();
    const wchar_t* roots[][2] = {{L"\\Naver\\Naver Whale\\User Data", L"whale.exe"}, {L"\\Google\\Chrome\\User Data", L"chrome.exe"},
                                 {L"\\Microsoft\\Edge\\User Data", L"msedge.exe"}};
    for (const auto& pair : roots) {
        const wchar_t* root = pair[0];
        std::wstring data = local + root;
        if (GetFileAttributesW(data.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        // "Local State" is large: its profile is read once a minute.
        static std::map<std::wstring, std::pair<std::wstring, ULONGLONG>> profiles;
        auto& known = profiles[data];
        if (!known.second || GetTickCount64() - known.second > 60000) known = {Json::ReadFile(data + L"\\Local State")["profile"]["last_used"].String(), GetTickCount64()};
        std::wstring profile = known.first;
        if (profile.empty() || profile.find_first_of(L"\\/.") != std::wstring::npos) profile = L"Default";
        std::wstring file = data + L"\\" + profile + L"\\History";
        if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        wchar_t address[2084]{};
        DWORD length = 2084;
        if (FAILED(UrlCreateFromPathW(file.c_str(), address, &length, 0))) continue;
        std::string path = Utf8(address) + "?mode=ro&nolock=1";
        // Nothing was written since: the same rows, and only their files are looked at again.
        static std::map<std::wstring, std::pair<unsigned long long, std::vector<DownloadRow>>> read;
        auto& [seen, rows] = read[file];
        const unsigned long long version = otb_sqlite_version(file.data(), file.size());
        if (version && seen == version) {
            AddRunningDownloads(found, rows, pair[1]);
            continue;
        }
        seen = 0;
        rows.clear();
        void* database = nullptr;
        void* statement = nullptr;
        if (sql.open(path.c_str(), &database, 65, nullptr) == 0 &&
            sql.prepare(database, "SELECT current_path, target_path, total_bytes, state FROM downloads WHERE state=0 OR state=2 ORDER BY start_time DESC LIMIT 8", -1,
                        &statement, nullptr) == 0) {
            seen = version;
            rows = ReadDownloadRows(sql, statement);
            AddRunningDownloads(found, rows, pair[1]);
        }
        if (statement) sql.finalize(statement);
        if (database) sql.close(database);
    }
    return ReadDownloadEntry(found);
}

// --- Steam: a game being downloaded or updated (its appmanifest, which Steam keeps writing meanwhile) ---

struct SteamDownload {
    std::wstring name, id;
    long long done = 0, total = 0;
};

std::wstring SteamValue(const std::string& text, const char* key) {
    std::string wanted = std::string("\"") + key + "\"";
    size_t at = text.find(wanted);
    if (at == std::string::npos) return L"";
    size_t open = text.find('"', at + wanted.size());
    size_t close = open == std::string::npos ? std::string::npos : text.find('"', open + 1);
    if (close == std::string::npos) return L"";
    return Wide(text.substr(open + 1, close - open - 1).c_str());
}

static std::vector<SteamDownload> ParseSteamGame(auto& found, auto& libraries) {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    ULONGLONG ticks = (ULONGLONG(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    for (const auto& library : libraries) {
        WIN32_FIND_DATAW entry{};
        std::wstring folder = library + L"\\steamapps\\";
        HANDLE search = FindFirstFileW((folder + L"appmanifest_*.acf").c_str(), &entry);
        if (search == INVALID_HANDLE_VALUE) continue;
        do {
            ULONGLONG written = (ULONGLONG(entry.ftLastWriteTime.dwHighDateTime) << 32) | entry.ftLastWriteTime.dwLowDateTime;
            if (ticks > written && ticks - written > 120ULL * 10000000ULL) continue;  // not touched lately: not downloading
            HANDLE file = CreateFileW((folder + entry.cFileName).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) continue;
            std::string text(32768, '\0');
            DWORD read = 0;
            ReadFile(file, text.data(), DWORD(text.size()), &read, nullptr);
            CloseHandle(file);
            text.resize(read);
            SteamDownload game;
            game.name = SteamValue(text, "name");
            game.id = SteamValue(text, "appid");
            game.total = _wtoi64(SteamValue(text, "BytesToDownload").c_str());
            game.done = _wtoi64(SteamValue(text, "BytesDownloaded").c_str());
            long long flags = _wtoi64(SteamValue(text, "StateFlags").c_str());
            bool busy = (flags & (1024 | 2 | 1048576)) != 0 || (game.total > 0 && game.done < game.total);
            if (busy && game.total > 0 && game.done < game.total) found.push_back(game);
        } while (FindNextFileW(search, &entry));
        FindClose(search);
    }
    return found;
}

std::vector<SteamDownload> SteamDownloads() {
    WorkSpan span("steam");
    std::vector<SteamDownload> found;
    // Steam writes its process id here and 0 when it leaves; without Steam nothing is downloaded.
    DWORD running = 0, size = sizeof(running);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"pid", RRF_RT_REG_DWORD, nullptr, &running, &size) == ERROR_SUCCESS && !running) return found;
    wchar_t root[MAX_PATH] = L"";
    size = sizeof(root);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, root, &size) != ERROR_SUCCESS) return found;
    std::wstring steam = root;
    std::replace(steam.begin(), steam.end(), L'/', L'\\');
    std::vector<std::wstring> libraries{steam};
    {
        HANDLE file = CreateFileW((steam + L"\\steamapps\\libraryfolders.vdf").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            std::string text(65536, '\0');
            DWORD read = 0;
            ReadFile(file, text.data(), DWORD(text.size()), &read, nullptr);
            CloseHandle(file);
            text.resize(read);
            for (size_t at = 0; (at = text.find("\"path\"", at)) != std::string::npos; at += 6) {
                size_t open = text.find('"', at + 6), close = open == std::string::npos ? open : text.find('"', open + 1);
                if (close == std::string::npos) break;
                std::wstring path = Wide(text.substr(open + 1, close - open - 1).c_str());
                for (size_t slash; (slash = path.find(L"\\\\")) != std::wstring::npos;) path.erase(slash, 1);
                if (_wcsicmp(path.c_str(), steam.c_str()) != 0) libraries.push_back(path);
            }
        }
    }
    return ParseSteamGame(found, libraries);
}

// Per-poll window snapshot so ExplorerCopy, ClaudeWindow and DiscordWindow share a single EnumWindows pass.
struct PollWindow {
    HWND handle = nullptr;
    bool visible = false;
    bool unowned = false;
    wchar_t className[64] = L"";
    std::wstring title;
    std::wstring leafExe;
};
// The list belongs to the worker's own loop; other threads see none and look for themselves. Only the pointer is
// per-thread: this toolchain frees C++ thread storage before running its destructors, which crashed the app as it ended.
thread_local const std::vector<PollWindow>* pollWindows = nullptr;

struct PollWindowScope {
    std::vector<PollWindow> windows;
    PollWindowScope() { pollWindows = &windows; }
    ~PollWindowScope() { pollWindows = nullptr; }
    PollWindowScope(const PollWindowScope&) = delete;
    PollWindowScope& operator=(const PollWindowScope&) = delete;
};

void RefreshPollWindows(std::vector<PollWindow>& windows) {
    windows.clear();
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto* list = reinterpret_cast<std::vector<PollWindow>*>(data);
        PollWindow entry;
        entry.handle = window;
        entry.visible = IsWindowVisible(window) != FALSE;
        entry.unowned = GetWindow(window, GW_OWNER) == nullptr;
        GetClassNameW(window, entry.className, ARRAYSIZE(entry.className));
        if (entry.unowned && (entry.visible || wcsncmp(entry.className, L"Chrome_WidgetWin", 16) == 0)) {
            entry.title = WindowTitle(window);
        }
        if (entry.unowned && (!entry.title.empty() || wcscmp(entry.className, L"OperationStatusWindow") == 0)) {
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            if (process) {
                const auto facts = window_table::Facts(window, process);
                entry.leafExe = Leaf(facts.executable);
            }
        }
        list->push_back(std::move(entry));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&windows));
}

// Explorer's copy / move dialog: "45% 완료" in its title.
int ExplorerCopy(HWND& single) {
    struct Read { int percent = -1, count = 0; HWND window = nullptr; } read;
    auto inspect = [&](HWND window, const wchar_t* kind, const wchar_t* title) {
        if (wcscmp(kind, L"OperationStatusWindow") != 0) return;
        int value = -1;
        for (const wchar_t* at = title; *at; ++at)
            if (iswdigit(*at)) {
                int number = _wtoi(at);
                const wchar_t* end = at;
                while (iswdigit(*end)) ++end;
                if (*end == L'%') {
                    value = number;
                    break;
                }
                at = end - 1;
            }
        ++read.count;
        read.window = window;
        read.percent = std::max(read.percent, std::max(0, value));
    };
    if (pollWindows) {
        for (const auto& entry : *pollWindows) {
            if (!entry.visible) continue;
            inspect(entry.handle, entry.className, entry.title.c_str());
        }
    } else {
        EnumWindows([](HWND window, LPARAM data) {
            wchar_t kind[64];
            if (!IsWindowVisible(window) || !GetClassNameW(window, kind, 64) || wcscmp(kind, L"OperationStatusWindow") != 0) return TRUE;
            const std::wstring title = WindowTitle(window);
            int value = -1;
            for (const wchar_t* at = title.c_str(); *at; ++at)
                if (iswdigit(*at)) {
                    int number = _wtoi(at);
                    const wchar_t* end = at;
                    while (iswdigit(*end)) ++end;
                    if (*end == L'%') {
                        value = number;
                        break;
                    }
                    at = end - 1;
                }
            auto& read = *reinterpret_cast<Read*>(data);
            ++read.count;
            read.window = window;
            read.percent = std::max(read.percent, std::max(0, value));
            return TRUE;
        }, LPARAM(&read));
    }
    single = read.count == 1 ? read.window : nullptr;
    return read.percent;
}

// what Explorer's progress dialog is doing — read from its words ("삭제하는 중", "Moving ...").
// 0 copy, 1 move, 2 delete, -1 not known.
int ExplorerOperation(IUIAutomation* automation) {
    HWND dialog = FindWindowW(L"OperationStatusWindow", nullptr);
    if (!automation || !dialog) return -1;
    Com<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(dialog, root.Put())) || !root) return -1;
    Com<IUIAutomationCondition> every;
    Com<IUIAutomationCacheRequest> cache;
    Com<IUIAutomationElementArray> found;
    if (FAILED(automation->CreateTrueCondition(every.Put())) || FAILED(automation->CreateCacheRequest(cache.Put()))) return -1;
    cache->AddProperty(UIA_NamePropertyId);
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, every.Get(), cache.Get(), found.Put())) || !found) return -1;
    int count = 0, kind = -1;
    found->get_Length(&count);
    for (int i = 0; i < count && i < 300 && kind < 0; ++i) {
        Com<IUIAutomationElement> element;
        if (FAILED(found->GetElement(i, element.Put())) || !element) continue;
        BSTR name = nullptr;
        if (FAILED(element->get_CachedName(&name)) || !name) continue;
        std::wstring text = Lower(name);
        SysFreeString(name);
        if (text.find(L"삭제") != std::wstring::npos || text.find(L"delet") != std::wstring::npos || text.find(L"휴지통") != std::wstring::npos ||
            text.find(L"recycl") != std::wstring::npos)
            kind = 2;
        else if (text.find(L"이동") != std::wstring::npos || text.find(L"moving") != std::wstring::npos)
            kind = 1;
        else if (text.find(L"복사") != std::wstring::npos || text.find(L"copying") != std::wstring::npos)
            kind = 0;
    }
    return kind;
}

HWND DiscordWindow();

static std::map<std::wstring, bool> InspectTaskbarButton(auto& lastWords, auto& alerts, auto& found) {
    int count = 0;
    found->get_Length(&count);
    auto text = [](IUIAutomationElement* element, PROPERTYID id) {
        VARIANT value;
        VariantInit(&value);
        std::wstring result;
        if (SUCCEEDED(element->GetCachedPropertyValue(id, &value)) && value.vt == VT_BSTR && value.bstrVal) result = value.bstrVal;
        VariantClear(&value);
        return result;
    };
    for (int i = 0; i < count && i < 200; ++i) {
        Com<IUIAutomationElement> element;
        if (FAILED(found->GetElement(i, element.Put())) || !element) continue;
        std::wstring id = text(element.Get(), UIA_AutomationIdPropertyId);
        if (id.rfind(L"Appid:", 0) != 0) continue;  // the app buttons ("Appid: <app id>")
        std::wstring app = id.substr(6);
        while (!app.empty() && app.front() == L' ') app.erase(0, 1);
        std::wstring name = text(element.Get(), UIA_NamePropertyId), help = text(element.Get(), UIA_HelpTextPropertyId),
                     status = text(element.Get(), UIA_ItemStatusPropertyId);
        std::wstring words = name + L" | " + help + L" | " + status;
        if (lastWords[app] != words) {
            lastWords[app] = words;
            Log("taskbar", "button " + Narrow(app) + ": " + Narrow(words));
        }
        std::wstring lower = Lower(help + L" " + status + L" " + name);
        bool badge = !status.empty() || lower.find(L"unread") != std::wstring::npos || lower.find(L"읽지") != std::wstring::npos ||
                     lower.find(L"mention") != std::wstring::npos || lower.find(L"알림") != std::wstring::npos ||
                     lower.find(L"메시지") != std::wstring::npos || lower.find(L"notification") != std::wstring::npos ||
                     lower.find(L"new message") != std::wstring::npos;
        alerts[app] = badge;
    }
    return alerts;
}

struct BadgeFrame {
    Com<IUIAutomationElement> element;
    HWND bar = nullptr;
    ULONGLONG since = 0;
} badgeFrame;  // the worker's; let go before its COM ends

// The element all of these buttons are children of, or none when they are not all in one.
static void TaskbarFrame(IUIAutomation* automation, const Com<IUIAutomationElementArray>& all, IUIAutomationCondition* buttons, Com<IUIAutomationElement>& frame) {
    int count = 0, children = 0;
    Com<IUIAutomationElement> first, parent;
    Com<IUIAutomationTreeWalker> walker;
    Com<IUIAutomationElementArray> among;
    if (FAILED(all->get_Length(&count)) || count <= 0 || FAILED(all->GetElement(0, first.Put())) || !first || FAILED(automation->get_RawViewWalker(walker.Put())) ||
        FAILED(walker->GetParentElement(first.Get(), parent.Put())) || !parent || FAILED(parent->FindAll(TreeScope_Children, buttons, among.Put())) || !among ||
        FAILED(among->get_Length(&children)) || children != count) return;
    frame = std::move(parent);
}

// Discord's mute and deafen switches in its window — on when checked, or when named for undoing it.
// Windows' taskbar buttons (hidden under the dock, still there) and whether each carries a badge.
std::map<std::wstring, bool> TaskbarAlerts(IUIAutomation* automation, std::map<std::wstring, std::wstring>& lastWords) {
    WorkSpan span("taskbar badges");
    std::map<std::wstring, bool> alerts;
    HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!automation || !bar) return alerts;
    Com<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(bar, root.Put())) || !root) return alerts;
    VARIANT kind;
    VariantInit(&kind);
    kind.vt = VT_I4;
    kind.lVal = UIA_ButtonControlTypeId;
    Com<IUIAutomationCondition> buttons;
    Com<IUIAutomationCacheRequest> cache;
    Com<IUIAutomationElementArray> found;
    if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, kind, buttons.Put())) || FAILED(automation->CreateCacheRequest(cache.Put())))
        return alerts;
    cache->AddProperty(UIA_NamePropertyId);
    cache->AddProperty(UIA_AutomationIdPropertyId);
    cache->AddProperty(UIA_HelpTextPropertyId);
    cache->AddProperty(UIA_ItemStatusPropertyId);
    // Only the app buttons ("Appid: ...") are looked at.
    if (auto apps = ButtonsNaming(automation, {}, {L"Appid:"})) buttons = std::move(apps);
    // Looking through the whole taskbar goes through the helpers of its old child windows each time. The app buttons all
    // stand in one frame: that is asked, and the whole taskbar again every minute or when the frame no longer answers.
    auto& [frame, frameBar, framed] = badgeFrame;
    int count = 0;
    if (frame && frameBar == bar && GetTickCount64() - framed < 60000 && SUCCEEDED(frame->FindAllBuildCache(TreeScope_Children, buttons.Get(), cache.Get(), found.Put())) && found &&
        SUCCEEDED(found->get_Length(&count)) && count > 0)
        return InspectTaskbarButton(lastWords, alerts, found);
    found.Reset();
    frame.Reset();
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, buttons.Get(), cache.Get(), found.Put())) || !found) return alerts;
    TaskbarFrame(automation, found, buttons.Get(), frame);
    frameBar = bar;
    framed = GetTickCount64();
    return InspectTaskbarButton(lastWords, alerts, found);
}

// the icon a real item of this kind would show, for a test item: the app (running, else where it is
// usually installed), or none for the kinds that show their own symbol.
std::wstring DummyIcon(Kind kind) {
    auto expand = [](const wchar_t* text) {
        wchar_t out[MAX_PATH * 2] = L"";
        ExpandEnvironmentStringsW(text, out, MAX_PATH * 2);
        return std::wstring(out);
    };
    auto first = [&](std::initializer_list<const wchar_t*> running, std::initializer_list<const wchar_t*> installed) {
        for (const wchar_t* leaf : running) {
            std::wstring path = ProcessPath(leaf);
            if (!path.empty()) return path;
        }
        for (const wchar_t* place : installed) {
            std::wstring path = expand(place);
            if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return path;
        }
        return std::wstring();
    };
    switch (kind) {
    case Kind::Transfer:
        return first({L"whale.exe", L"chrome.exe", L"msedge.exe"},
                     {L"%ProgramFiles%\\Naver\\Naver Whale\\Application\\whale.exe", L"%ProgramFiles(x86)%\\Naver\\Naver Whale\\Application\\whale.exe",
                      L"%ProgramFiles%\\Google\\Chrome\\Application\\chrome.exe", L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe"});
    case Kind::Call: {
        std::wstring path = first({L"Discord.exe"}, {L"%LOCALAPPDATA%\\Discord\\Update.exe"});
        return path.empty() ? L"shell:AppsFolder\\com.squirrel.Discord.Discord" : path;
    }
    case Kind::Claude: return first({L"claude.exe"}, {L"%LOCALAPPDATA%\\AnthropicClaude\\claude.exe", L"%LOCALAPPDATA%\\Programs\\Claude\\Claude.exe"});
    case Kind::Steam: return first({L"steam.exe"}, {L"%ProgramFiles(x86)%\\Steam\\steam.exe", L"%ProgramFiles%\\Steam\\steam.exe"});
    case Kind::Phone: return L"shell:AppsFolder\\Microsoft.YourPhone_8wekyb3d8bbwe!App";
    default: return L"";  // the microphone, focus, charging, earbuds and do not disturb show their symbol
    }
}

bool DiscordDeafenName(const std::wstring& text);
bool DiscordMuteName(const std::wstring& text);

bool DisconnectControl(const std::wstring& text) {
    return text.rfind(L"disconnect", 0) == 0 || text.rfind(L"leave call", 0) == 0 ||
           text.rfind(L"\uc5f0\uacb0 \uc885\ub8cc", 0) == 0 || text.rfind(L"\ud1b5\ud654 \uc885\ub8cc", 0) == 0 ||
           text.rfind(L"\uc5f0\uacb0 \ub04a\uae30", 0) == 0 || text.rfind(L"\ud1b5\ud654 \ub098\uac00\uae30", 0) == 0;
}
static void ReadDiscordControls(auto& automation, bool& muted, bool& deafened, bool& canLeave, auto& root) {
    VARIANT button, check;
    VariantInit(&button);
    VariantInit(&check);
    button.vt = check.vt = VT_I4;
    button.lVal = UIA_ButtonControlTypeId;
    check.lVal = UIA_CheckBoxControlTypeId;
    Com<IUIAutomationCondition> buttons, checks, either;
    Com<IUIAutomationCacheRequest> cache;
    Com<IUIAutomationElementArray> found;
    if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, button, buttons.Put())) ||
        FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, check, checks.Put())) ||
        FAILED(automation->CreateOrCondition(buttons.Get(), checks.Get(), either.Put())) || FAILED(automation->CreateCacheRequest(cache.Put())))
        return;
    cache->AddProperty(UIA_NamePropertyId);
    cache->AddProperty(UIA_ToggleToggleStatePropertyId);
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, either.Get(), cache.Get(), found.Put())) || !found) return;
    int count = 0;
    found->get_Length(&count);
    for (int i = 0; i < count && i < 2000; ++i) {
        Com<IUIAutomationElement> element;
        if (FAILED(found->GetElement(i, element.Put())) || !element) continue;
        BSTR name = nullptr;
        if (FAILED(element->get_CachedName(&name)) || !name) continue;
        std::wstring text = Lower(name);
        SysFreeString(name);
        VARIANT state;
        VariantInit(&state);
        bool on = SUCCEEDED(element->GetCachedPropertyValue(UIA_ToggleToggleStatePropertyId, &state)) && state.vt == VT_I4 && state.lVal == 1;
        VariantClear(&state);
        if (DisconnectControl(text)) canLeave = true;
        bool deafen = DiscordDeafenName(text);
        bool mute = DiscordMuteName(text);
        bool undo = text.find(L"해제") != std::wstring::npos || text.rfind(L"un", 0) == 0;
        if (deafen && (on || undo)) deafened = true;
        if (mute && (on || undo)) muted = true;
    }
}

void ReadDiscord(IUIAutomation* automation, HWND window, bool& muted, bool& deafened, bool& canLeave) {
    muted = deafened = canLeave = false;
    if (!automation || !window) return;
    Com<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(window, root.Put())) || !root) return;
    return ReadDiscordControls(automation, muted, deafened, canLeave, root);
}

HWND ClaudeWindow(std::wstring& title) {
    if (pollWindows) {
        for (const auto& entry : *pollWindows) {
            if (!entry.visible || !entry.unowned || entry.title.empty()) continue;
            if (_wcsicmp(entry.leafExe.c_str(), L"claude.exe") != 0) continue;
            title = entry.title;
            return entry.handle;
        }
        title.clear();
        return nullptr;
    }
    struct Look {
        HWND found = nullptr;
        std::wstring title;
    } look;
    EnumWindows([](HWND window, LPARAM data) {
        if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return TRUE;
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        if (!process) return TRUE;
        const auto facts = window_table::Facts(window, process);
        if (_wcsicmp(Leaf(facts.executable).c_str(), L"claude.exe") != 0) return TRUE;
        std::wstring text = WindowTitle(window);
        if (text.empty()) return TRUE;
        auto* into = reinterpret_cast<Look*>(data);
        into->found = window;
        into->title = std::move(text);
        return FALSE;
    }, LPARAM(&look));
    title = look.title;
    return look.found;
}

// The stop key of Claude's answer, kept between two looks: while that very button is still there under its name, the window
// is answering, and its whole tree (thousands of elements in a long chat) need not be walked again to say so.
struct ClaudeStopKey {
    HWND window = nullptr;
    Com<IUIAutomationElement> button;

    bool StillThere(HWND asked) {
        BSTR name = nullptr;
        const bool there = button && window == asked && SUCCEEDED(button->get_CurrentName(&name)) && name && Names(Lower(name));
        SysFreeString(name);
        if (!there) *this = {};
        return there;
    }

    static bool HasWord(const std::wstring& text, const wchar_t* word) {
        const size_t len = wcslen(word);
        const auto isWordChar = [](wchar_t c) {
            return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9');
        };
        for (size_t pos = text.find(word); pos != std::wstring::npos; pos = text.find(word, pos + len)) {
            const bool leftOk = pos == 0 || !isWordChar(text[pos - 1]);
            const bool rightOk = pos + len >= text.size() || !isWordChar(text[pos + len]);
            if (leftOk && rightOk) return true;
        }
        return false;
    }

    static bool IsDictationOrRecording(const std::wstring& text) {
        for (const wchar_t* skip : {L"dictation", L"record", L"받아쓰기", L"녹음", L"録音", L"音声入力", L"录音", L"听写"}) {
            if (text.find(skip) != std::wstring::npos) return true;
        }
        return false;
    }

    static bool Names(const std::wstring& text) {
        if (IsDictationOrRecording(text)) return false;
        return HasWord(text, L"stop") ||
               text.find(L"중지") != std::wstring::npos || text.find(L"停止") != std::wstring::npos;
    }
};
ClaudeStopKey claudeStopKey;  // the worker's; let go before its COM apartment ends

bool ClaudeAnswering(IUIAutomation* automation, HWND window) {
    if (!automation || !window) return false;
    if (claudeStopKey.StillThere(window)) return true;
    Com<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(window, root.Put())) || !root) return false;
    VARIANT button;
    VariantInit(&button);
    button.vt = VT_I4;
    button.lVal = UIA_ButtonControlTypeId;
    Com<IUIAutomationCondition> buttons;
    if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, button, buttons.Put()))) return false;
    Com<IUIAutomationCacheRequest> cache;
    if (FAILED(automation->CreateCacheRequest(cache.Put()))) return false;
    cache->AddProperty(UIA_NamePropertyId);
    Com<IUIAutomationElementArray> found;
    if (auto stops = ButtonsNaming(automation, {L"stop", L"중지", L"停止"})) buttons = std::move(stops);
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, buttons.Get(), cache.Get(), found.Put())) || !found) return false;
    int count = 0;
    found->get_Length(&count);
    for (int i = 0; i < count && i < 600; ++i) {
        Com<IUIAutomationElement> element;
        if (FAILED(found->GetElement(i, element.Put())) || !element) continue;
        BSTR name = nullptr;
        if (SUCCEEDED(element->get_CachedName(&name)) && name) {
            std::wstring text = Lower(name);
            SysFreeString(name);
            if (ClaudeStopKey::Names(text)) {
                claudeStopKey.window = window;
                claudeStopKey.button = element;
                return true;
            }
        }
    }
    return false;
}

std::wstring ClaudeChat(std::wstring title) {
    for (const wchar_t* tail : {L" - Claude", L" – Claude", L" | Claude"}) {
        size_t at = title.rfind(tail);
        if (at != std::wstring::npos && at + wcslen(tail) == title.size()) title.resize(at);
    }
    if (title.empty() || title == L"Claude") return loc::Say(L"Claude 답변 중", L"Claude is answering", L"Claude が回答中", L"Claude 正在回答");
    return title;
}

// --- the worker ---

// When a reader is due. The readers all run on the worker's one-second turn: a `lead` makes a reader's second look come
// that much earlier, so that from then on the heavy ones fall into different seconds instead of all into the same one.
class Turn {
public:
    Turn(ULONGLONG period, ULONGLONG lead) : period(period), lead(lead) {}
    bool Due(ULONGLONG now, bool unhurried = false) {
        if (last && now - last < (unhurried ? otb_idle_pause(uint32_t(period)) : period)) return false;
        last = last ? now : now - lead;
        return true;
    }

private:
    ULONGLONG period, lead, last = 0;
};

bool Wanted(const Json& settings, const char* key) { return settings[key].Bool(true); }

static void AddQuietMode(ULONGLONG& now, auto& items) {
    static std::mutex quietGate;
    static std::shared_ptr<DoNotDisturb> quiet;
    static ULONGLONG quietRead = 0, quietSince = 0;
    std::shared_ptr<DoNotDisturb> instance;
    {
        std::lock_guard<std::mutex> qlock(quietGate);
        if (!quiet) quiet = std::make_shared<DoNotDisturb>(nullptr);
        instance = quiet;
    }
    if (now - quietRead >= 2000) {
        quietRead = now;
        instance->Refresh();
    }
    DoNotDisturb::State state = instance->Read();
    // not while only an automatic rule holds it (a video in full screen turned it on).
    if (state.available && state.enabled && !state.automatic) {
        if (!quietSince) quietSince = now;
        Item item;
        item.kind = Kind::Quiet;
        item.seconds = double(now - quietSince) / 1000;
        item.title = loc::Say(L"방해 금지", L"Do not disturb", L"応答不可", L"勿扰");
        long long minutes = (long long)(item.seconds / 60);
        item.detail = minutes >= 60 ? Count(minutes / 60, L"%d시간째 켜짐", L"On for %d h", L"%d 時間オン", L"已开启 %d 小时")
                     : minutes > 0  ? Count(minutes, L"%d분째 켜짐", L"On for %d min", L"%d 分オン", L"已开启 %d 分钟")
                                    : loc::Say(L"켜짐", L"On", L"オン", L"已开启");
        item.key = L"quiet|" + std::to_wstring(quietSince);
        items.push_back(item);
    } else {
        quietSince = 0;
    }
    std::lock_guard<std::mutex> lock(gate);
    quietSwitch = [instance] {
        instance->Toggle();
    };
}

static void AddPrivacyIndicators(Json& settings, auto& items, auto& mic, auto& cam, bool& call) {
    // Microphone and camera (other than Discord's call microphone).
    if (Wanted(settings, "LivePrivacy")) {
        std::vector<std::wstring> apps;
        bool micOn = false, camOn = false;
        std::wstring firstPath;
        for (const auto& use : mic) {
            if (call && Lower(Leaf(use.app)) == L"discord.exe") continue;
            if (Wanted(settings, "LivePhone") && phone_calls::Identify(use.app) != phone_calls::Client::None) continue;
            if (firstPath.empty() && use.app.find(L'\\') != std::wstring::npos) firstPath = use.app;
            micOn = true;
            std::wstring name = AppName(use.app);
            if (std::find(apps.begin(), apps.end(), name) == apps.end()) apps.push_back(name);
        }
        for (const auto& use : cam) {
            if (firstPath.empty() && use.app.find(L'\\') != std::wstring::npos) firstPath = use.app;
            camOn = true;
            std::wstring name = AppName(use.app);
            if (std::find(apps.begin(), apps.end(), name) == apps.end()) apps.push_back(name);
        }
        if (micOn || camOn) {
            Item item;
            item.kind = Kind::Privacy;
            item.title = micOn && camOn ? loc::Say(L"마이크·카메라 사용 중", L"Microphone and camera in use", L"マイク・カメラ使用中", L"麦克风和摄像头使用中")
                        : micOn        ? loc::Say(L"마이크 사용 중", L"Microphone in use", L"マイク使用中", L"麦克风使用中")
                                       : loc::Say(L"카메라 사용 중", L"Camera in use", L"カメラ使用中", L"摄像头使用中");
            for (size_t i = 0; i < apps.size(); ++i) item.detail += (i ? L", " : L"") + apps[i];
            item.key = item.title + L"|" + item.detail;
            item.icon = firstPath;
            items.push_back(item);
        }
    }
}

static void AddDiscordCall(HRESULT& init, auto& automation, ULONGLONG& now, auto& items, bool& call) {
    // Discord's mute and deafen, read every 2 s during a call.
    {
        static ULONGLONG discordRead = 0;
        static AppWindow discordOwner;
        if (call && now - discordRead >= 2000) {
            discordRead = now;
            if (!automation && SUCCEEDED(init))
                automation = CreateAutomationClient();
            bool muted = false, deafened = false, canLeave = false;
            const HWND source = DiscordWindow();
            ReadDiscord(automation.Get(), source, muted, deafened, canLeave);
            discordOwner = canLeave ? WindowIdentity(source) : AppWindow{};
            discordMuted = muted;
            discordDeafened = deafened;
        } else if (!call) {
            discordMuted = discordDeafened = false;
            discordOwner = {};
            discordRead = 0;
        }
        if (call && discordOwner.handle) {
            for (auto& item : items) if (item.kind == Kind::Call) {
                item.sourceWindow = discordOwner.handle;
                item.launchTarget = discordOwner.executable;
                item.sourceStarted = discordOwner.started;
                break;
            }
        }
    }
    {
        static bool wasCall = false;
        if (call != wasCall) {
            wasCall = call;
            Log("live", call ? "Discord call found" : "Discord call ended");
        }
    }
}

static void AddCallActivity(Json& settings, auto& items, auto& mic, bool& call) {
    if (Wanted(settings, "LiveCall"))
        for (const auto& use : mic)
            if (Lower(Leaf(use.app)) == L"discord.exe") {
                Item item;
                item.kind = Kind::Call;
                item.seconds = SinceFiletime(use.since);
                item.title = loc::Say(L"디스코드 통화 중", L"Discord call", L"Discord 通話中", L"Discord 通话中");
                CountUp(item, GetTickCount64(), Clock);
                item.icon = use.app;
                item.key = L"discord|" + std::to_wstring(use.since);
                items.push_back(item);
                call = true;
                break;
            }

    // Both clients report capture through their package or the actual recording executable.
    if (Wanted(settings, "LivePhone")) {
        std::set<phone_calls::Client> phones;
        for (const auto& use : mic) {
            const auto client = phone_calls::Identify(use.app);
            if (client != phone_calls::Client::None && phones.insert(client).second) {
                Item item;
                item.kind = Kind::Phone;
                item.seconds = SinceFiletime(use.since);
                item.title = client == phone_calls::Client::Samsung
                    ? loc::Say(L"삼성 전화 통화 중", L"Samsung Phone call", L"Samsung 電話で通話中", L"三星电话通话中")
                    : loc::Say(L"휴대폰과 연결 통화 중", L"Phone Link call", L"スマートフォン連携で通話中", L"手机连接通话中");
                CountUp(item, GetTickCount64(), Clock);
                item.key = std::wstring(client == phone_calls::Client::Samsung ? L"phone:samsung|" : L"phone:link|") + std::to_wstring(use.since);
                item.icon = L"shell:AppsFolder\\" + std::wstring(phone_calls::AppId(client));
                items.push_back(item);
            }
        }
    }
}

static void CreateSampleActivity(auto& items, int& dummies, double& age, auto& clock, auto& kinds, int& added) {
    for (const auto& dummy : kinds) {
        if (added >= dummies) break;
        bool taken = std::any_of(items.begin(), items.end(), [&](const Item& real) { return real.kind == dummy.kind; });
        if (taken || (dummyGone & (1u << unsigned(dummy.kind)))) continue;
        Item item;
        item.kind = dummy.kind;
        item.title = dummy.title;
        item.key = L"dummy|" + std::to_wstring(int(dummy.kind));
        item.seconds = age;
        item.icon = DummyIcon(dummy.kind);
        switch (dummy.kind) {
        case Kind::Transfer: {
            item.progress = std::fmod(age / 20, 1.0);
            item.detail = std::to_wstring(int(item.progress * 100)) + L"% · 12.4MB/s";
            break;
        }
        case Kind::Steam:
            item.progress = std::fmod(age / 30, 1.0);
            item.detail = std::to_wstring(int(item.progress * 100)) + L"% · " + Left(clock(30 - std::fmod(age, 30)));
            break;
        case Kind::Claude: item.detail = Count(int(age / 60), L"%d분째 생각 중", L"Thinking for %d min", L"%d 分考え中", L"已思考 %d 分钟"); break;
        case Kind::Privacy: item.detail = L"테스트 앱"; break;
        case Kind::Charging:
            item.progress = std::fmod(.35 + age / 120, 1.0);
            item.detail = std::to_wstring(int(item.progress * 100)) + L"% · " + UntilFull((long long)(60 * (1 - item.progress)));
            break;
        case Kind::Buds: item.detail = BudsLevels(80, 75, 60); break;
        case Kind::Focus: item.detail = Left(clock(std::max(0.0, 1500 - age))); break;
        case Kind::Quiet: item.detail = Count(int(age / 60), L"%d분째 켜짐", L"On for %d min", L"%d 分オン", L"已开启 %d 分钟"); break;
        default: item.detail = clock(age); break;
        }
        items.push_back(item);
        ++added;
    }
}

static void AddSampleActivities(ULONGLONG& now, Json& settings, auto& items) {
    // test items (settings: 테스트용 더미 Now Bar), each of a kind nothing real shows now, with moving
    // progress and times; their card keys do nothing.
    {
        int dummies = std::clamp(int(settings["NowBarDummy"].Number(0)), 0, 10);
        // a higher count than before brings the closed ones back.
        static int dummiesBefore = 0;
        if (dummies > dummiesBefore) dummyGone = 0;
        dummiesBefore = dummies;
        static ULONGLONG dummyFrom = 0;
        if (!dummies) dummyFrom = 0;
        else if (!dummyFrom) dummyFrom = now;
        double age = double(now - dummyFrom) / 1000;
        wchar_t windows[MAX_PATH] = L"";
        GetWindowsDirectoryW(windows, MAX_PATH);
        auto clock = [](double seconds) {
            long long s = (long long)seconds;
            wchar_t text[16];
            swprintf(text, 16, L"%lld:%02lld", s / 60, s % 60);
            return std::wstring(text);
        };
        struct Dummy {
            Kind kind;
            std::wstring title;
        };
        // up to ten, one of each live kind (a Now Bar item is told apart by its kind).
        const Dummy kinds[] = {{Kind::Transfer, L"테스트 파일.zip"},     {Kind::Call, L"디스코드 통화 중 (테스트)"}, {Kind::Claude, L"테스트 채팅"},
                               {Kind::Steam, L"테스트 게임 업데이트"},     {Kind::Privacy, L"마이크 사용 중"},          {Kind::Phone, L"휴대폰 통화 (테스트)"},
                               {Kind::Focus, L"집중 모드 (테스트)"},       {Kind::Charging, L"충전 중 (테스트)"},       {Kind::Buds, L"Galaxy Buds (테스트)"},
                               {Kind::Quiet, L"방해 금지 (테스트)"}};
        int added = 0;
        CreateSampleActivity(items, dummies, age, clock, kinds, added);
    }
}

static void AddSteamActivity(ULONGLONG& now, auto& items, Turn& steam, auto& steamNow, auto& steamLast) {
    static std::map<std::wstring, double> steamSpeed;
    if (steam.Due(now)) {
        steamNow = SteamDownloads();
        for (const auto& game : steamNow) {
            auto& last = steamLast[game.id];
            if (last.second && now > last.second && game.done > last.first) {
                double rate = double(game.done - last.first) * 1000.0 / double(now - last.second);
                double& speed = steamSpeed[game.id];
                speed = speed > 0 ? speed * .6 + rate * .4 : rate;
            }
            if (game.done != last.first) last = {game.done, now};
        }
    }
    if (!steamNow.empty()) {
        const SteamDownload& game = steamNow.front();
        Item item;
        item.kind = Kind::Steam;
        item.title = steamNow.size() > 1 ? Count(steamNow.size(), L"게임 %d개 받는 중", L"Downloading %d games", L"%d 本のゲームをダウンロード中", L"正在下载 %d 个游戏") : game.name;
        item.progress = std::clamp(double(game.done) / double(game.total), 0.0, 1.0);
        double speed = steamSpeed[game.id];
        item.detail = std::to_wstring(int(item.progress * 100)) + L"%" + (speed > 0 ? L" · " + Bytes(speed) + L"/s" : L"");
        item.key = L"steam|" + game.id;
        wchar_t exe[MAX_PATH] = L"";
        DWORD size = sizeof(exe);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamExe", RRF_RT_REG_SZ, nullptr, exe, &size) == ERROR_SUCCESS) {
            item.icon = exe;
            std::replace(item.icon.begin(), item.icon.end(), L'/', L'\\');
        }
        items.push_back(item);
        std::lock_guard<std::mutex> lock(gate);
        appProgress[L"steam.exe"] = item.progress;
    } else {
        std::lock_guard<std::mutex> lock(gate);
        appProgress.erase(L"steam.exe");
    }
}

static void ReadQuietMode(bool&, bool&, ULONGLONG&, ULONGLONG& now, Json& settings, auto& items) {
    WorkSpan span("quiet mode");
    // Do not disturb, while it is on. Charging live activity has been removed by design.
    if (Wanted(settings, "LiveQuiet")) {
        AddQuietMode(now, items);
    }
}

static void AddTransferProgress(auto& speeds, auto& downloads, auto& items) {
    const Download& first = downloads.front();
    Item item;
    item.kind = Kind::Transfer;
    item.title = downloads.size() > 1 ? Count(downloads.size(), L"파일 %d개 받는 중", L"Downloading %d files", L"%d 個のファイルをダウンロード中", L"正在下载 %d 个文件") : first.name;
    double speed = 0;
    long long received = 0, total = 0;
    for (const auto& download : downloads) {
        speed += speeds[download.path];
        received += download.received;
        total = total >= 0 && download.total > 0 ? total + download.total : -1;
    }
    std::wstring rate = speed > 0 ? L" · " + Bytes(speed) + L"/s" : L"";
    if (total > 0) {
        item.progress = std::clamp(double(received) / double(total), 0.0, 1.0);
        item.detail = std::to_wstring(int(item.progress * 100)) + L"%" + rate;
    } else {
        item.detail = Bytes(double(received)) + rate;
    }
    item.key = L"download|" + first.path;
    item.icon = first.browser.empty() ? L"" : ProcessPath(first.browser.c_str());
    items.push_back(item);
}

static void ReadClaude(HRESULT& init, auto& automation, ULONGLONG& lastClaude, ULONGLONG& claudeSince,
    bool& claudeAnswering, std::wstring& claudeTitle, AppWindow& claudeOwner, ULONGLONG& now) {
    WorkSpan span("claude");
    lastClaude = now;
    std::wstring title;
    HWND window = ClaudeWindow(title);
    bool answering = false;
    if (window) {
        if (!automation && SUCCEEDED(init))
            automation = CreateAutomationClient();
        ULONGLONG asked = GetTickCount64();
        answering = ClaudeAnswering(automation.Get(), window);
        static bool slowLogged = false;
        if (GetTickCount64() - asked > 400 && !slowLogged) {
            slowLogged = true;
            Log("live", "Claude window read took " + std::to_string(GetTickCount64() - asked) + " ms");
        }
    }
    // a hidden Claude window stops updating what UI Automation sees, so its stop key stays after
    // the answer is done. Its flash or notification ends it; the stop key then counts again only once
    // the window has been in front (read fresh) or shows no stop key.
    static bool staleStop = false;
    if (claudeAnswering && claudeSignal.load() > claudeSince) {
        claudeAnswering = false;
        staleStop = true;
        Log("live", "Claude answer ended (its window flashed or it sent a notification)");
    }
    if (staleStop) {
        bool front = window && GetForegroundWindow() == window;
        if (!answering || front) staleStop = false;  // read fresh: what it shows counts again
        else answering = false;
    }
    if (answering && !claudeAnswering) claudeSince = now;
    claudeAnswering = answering;
    claudeTitle = ClaudeChat(title);
    claudeOwner = answering ? WindowIdentity(window) : AppWindow{};
}

static void AddFileOperation(auto& items, HWND& singleCopy, int& copy, int& operation) {
    Item item;
    item.kind = Kind::Transfer;
    item.title = operation == 2   ? loc::Say(L"파일 삭제 중", L"Deleting files", L"ファイルを削除中", L"正在删除文件")
                 : operation == 1 ? loc::Say(L"파일 이동 중", L"Moving files", L"ファイルを移動中", L"正在移动文件")
                 : operation == 0 ? loc::Say(L"파일 복사 중", L"Copying files", L"ファイルをコピー中", L"正在复制文件")
                                  : loc::Say(L"파일 작업 중", L"Working on files", L"ファイルを処理中", L"正在处理文件");
    item.progress = copy / 100.0;
    item.detail = Count(copy, L"%d% 완료", L"%d% done", L"%d% 完了", L"已完成 %d%");
    item.key = L"copy|" + std::to_wstring(operation);
    {
        wchar_t windows[MAX_PATH] = L"";
        GetWindowsDirectoryW(windows, MAX_PATH);
        item.icon = std::wstring(windows) + L"\\explorer.exe";
        const auto source = WindowIdentity(singleCopy);
        if (source.handle && _wcsicmp(source.executable.c_str(), item.icon.c_str()) == 0) {
            item.sourceWindow = source.handle;
            item.sourceStarted = source.started;
            item.launchTarget = source.executable;
        }
    }
    items.push_back(item);
}

static void CollectDownloads(HRESULT& init, auto& automation, auto& lastSize, auto& speeds, auto& downloads, ULONGLONG& now,
    auto& items) {
    HWND singleCopy = nullptr;
    int copy = ExplorerCopy(singleCopy);
    // copying, moving or deleting (read every 2 s while the dialog is there).
    static int operation = -1;
    static ULONGLONG operationRead = 0;
    if (copy < 0) {
        operation = -1;
    } else if (now - operationRead >= 2000 || operation < 0) {
        operationRead = now;
        if (!automation && SUCCEEDED(init))
            automation = CreateAutomationClient();
        int read = ExplorerOperation(automation.Get());
        if (read >= 0) operation = read;
    }
    {
        std::map<std::wstring, double> progress;
        std::map<std::wstring, std::pair<long long, long long>> sums;
        for (const auto& download : downloads)
            if (!download.browser.empty() && download.total > 0) {
                sums[download.browser].first += download.received;
                sums[download.browser].second += download.total;
            }
        for (const auto& [program, sum] : sums) progress[program] = std::clamp(double(sum.first) / double(sum.second), 0.0, 1.0);
        if (copy >= 0) progress[L"explorer.exe"] = copy / 100.0;
        std::lock_guard<std::mutex> lock(gate);
        auto steam = appProgress.find(L"steam.exe");
        if (steam != appProgress.end()) progress[L"steam.exe"] = steam->second;
        appProgress = progress;
    }
    if (!downloads.empty()) {
        AddTransferProgress(speeds, downloads, items);
    } else if (copy >= 0) {
        AddFileOperation(items, singleCopy, copy, operation);
    }
    for (auto it = lastSize.begin(); it != lastSize.end();)
        it = std::any_of(downloads.begin(), downloads.end(), [&](const Download& d) { return d.path == it->first; }) ? std::next(it) : lastSize.erase(it);
}

static std::wstring FocusLeft(double seconds) { return Left(Clock(std::ceil(seconds))); }

static void AddFocusSession(ULONGLONG& now, auto& items) {
    std::lock_guard<std::mutex> lock(gate);
    if (focusLength && now - focusStart >= focusLength) {
        focusLength = 0;
        MessageBeep(MB_ICONASTERISK);
    }
    if (focusLength) {
        Item item;
        item.kind = Kind::Focus;
        item.seconds = double(focusLength - (now - focusStart)) / 1000;
        item.total = double(focusLength) / 1000;
        item.progress = 1 - item.seconds / item.total;
        item.title = loc::Say(L"집중 세션", L"Focus session", L"集中セッション", L"专注时段");
        item.counts = -1;
        item.measured = now;
        item.wording = FocusLeft;
        item.detail = FocusLeft(item.seconds);
        item.key = L"focus|" + std::to_wstring(focusStart);
        items.push_back(item);
    }
}

static void PublishChanges(std::wstring& signature, auto& items) {
    // Dismissed ones stay away until their key changes.
    std::vector<Item> shown;
    std::wstring next;
    {
        std::lock_guard<std::mutex> lock(gate);
        for (auto& item : items) {
            auto put = dismissed.find(item.kind);
            if (put != dismissed.end() && put->second == item.key) continue;
            shown.push_back(item);
        }
        std::stable_sort(shown.begin(), shown.end(), [](const Item& a, const Item& b) { return a.kind < b.kind; });
        // The times and amounts move by the watchers' own clocks: only what is there, and its name, count.
        for (const auto& item : shown) next += std::to_wstring(int(item.kind)) + L"|" + item.key + L"|" + item.title + L"|" + std::to_wstring(ULONG_PTR(item.sourceWindow)) + L":" + std::to_wstring(item.sourceStarted) + L"\n";
        current = shown;
    }
    if (next != signature) {
        signature = next;
        activity::LiveChanged();
    }
}

static void CollectAssistantActivity(HRESULT& init, auto& automation, auto& lastSize, auto& speeds, ULONGLONG& lastDownloads,
    auto& downloads, ULONGLONG& now, Json& settings, auto& items, auto& mic) {
    if (Wanted(settings, "LiveAntigravity") || Wanted(settings, "LiveChatGPT") || Wanted(settings, "LiveGemini") ||
        Wanted(settings, "LiveStrata") || Wanted(settings, "LiveLMStudio") || Wanted(settings, "LiveOpenCode") ||
        Wanted(settings, "LiveQuickShare")) {
        if (!automation && SUCCEEDED(init))
            automation = CreateAutomationClient();
    }
    for (auto& item : AssistantItems(automation.Get(), settings)) items.push_back(std::move(item));
    for (auto& item : SamsungItems(automation.Get(), settings)) items.push_back(std::move(item));
    for (auto& item : PrismOverrideItems(settings)) items.push_back(std::move(item));
    {
        bool bixbyListening = false;
        for (const auto& use : mic) bixbyListening = bixbyListening || IsBixbyWindow(L"", use.app);
        for (auto& item : BixbyItems(settings, bixbyListening)) items.push_back(std::move(item));
    }

    // Downloads and copies.
    if (Wanted(settings, "LiveTransfer")) {
        if (now - lastDownloads >= 2000) {
            lastDownloads = now;
            downloads = BrowserDownloads();
        }
        for (auto& download : downloads) {
            long long size = FileSize(download.path);
            if (size >= 0) download.received = size;
            auto& last = lastSize[download.path];
            if (last.second && now > last.second && download.received >= last.first) {
                double rate = double(download.received - last.first) * 1000.0 / double(now - last.second);
                double& speed = speeds[download.path];
                speed = speed > 0 ? speed * .6 + rate * .4 : rate;
            }
            last = {download.received, now};
        }
        CollectDownloads(init, automation, lastSize, speeds, downloads, now, items);
    }
}

static void InspectTaskbar(HRESULT& init, auto& automation, ULONGLONG& now) {
    static Turn taskbar(3000, 1000);
    static std::map<std::wstring, std::wstring> lastWords;
    if (taskbar.Due(now, true)) {
        if (!automation && SUCCEEDED(init))
            automation = CreateAutomationClient();
        std::map<std::wstring, bool> found = TaskbarAlerts(automation.Get(), lastWords);
        std::lock_guard<std::mutex> lock(gate);
        appAlerts = std::move(found);
    }
}

static std::wstring Thinking(double seconds) {
    const long long minutes = (long long)(seconds / 60);
    return minutes > 0 ? Count(minutes, L"%d분째 생각 중", L"Thinking for %d min", L"%d 分考え中", L"已思考 %d 分钟")
                       : Count((long long)seconds, L"%d초째 생각 중", L"Thinking for %d s", L"%d 秒考え中", L"已思考 %d 秒");
}

static void AddClaudeItem(ULONGLONG& claudeSince, std::wstring& claudeTitle, AppWindow& claudeOwner, ULONGLONG& now,
    auto& items) {
    Item item;
    item.kind = Kind::Claude;
    item.seconds = double(now - claudeSince) / 1000;
    item.title = claudeTitle;
    item.icon = claudeOwner.handle ? claudeOwner.executable : ProcessPath(L"claude.exe");
    item.sourceWindow = claudeOwner.handle;
    item.sourceStarted = claudeOwner.started;
    item.launchTarget = claudeOwner.executable;
    CountUp(item, now, Thinking);
    item.key = L"claude|" + std::to_wstring(claudeSince);
    items.push_back(item);
}

static void RememberMicrophoneUse(auto& mic) {
    // who holds the microphone, written down when that changes (to check the call's detection).
    {
        static std::wstring heard = L"-";
        std::wstring now;
        for (const auto& use : mic) now += Leaf(use.app) + L" ";
        if (now != heard) {
            heard = now;
            Log("live", "microphone in use by: " + (now.empty() ? std::string("nobody") : Utf8(now)));
        }
    }
}

static void CollectGameActivity(HRESULT& init, auto& automation, ULONGLONG& now, Json& settings, auto& items) {
    // Steam downloading or updating a game (read every 3 s).
    if (Wanted(settings, "LiveSteam")) {
        static Turn steam(3000, 2000);
        static std::vector<SteamDownload> steamNow;
        static std::map<std::wstring, std::pair<long long, ULONGLONG>> steamLast;
        AddSteamActivity(now, items, steam, steamNow, steamLast);
    }
    // the badges apps put on their Windows taskbar buttons (Discord's red dot for unread messages is an
    // overlay icon, given only to Windows' own taskbar): its hidden buttons are read every 3 s through UI
    // Automation — a button whose words or status carry more than "<app> - N windows" has one.
    {
        InspectTaskbar(init, automation, now);
    }
}

static void CollectClaudeActivity(HRESULT& init, auto& automation, ULONGLONG& lastClaude, ULONGLONG& claudeSince,
    bool& claudeAnswering, std::wstring& claudeTitle, AppWindow& claudeOwner, ULONGLONG& now, Json& settings, auto& items) {
    // Claude answering (the UI is read every 3 s; every 6 s while nobody uses the PC and no answer is running).
    if (Wanted(settings, "LiveClaude")) {
        if (now - lastClaude >= (claudeAnswering ? 3000 : otb_idle_pause(3000))) {
            ReadClaude(init, automation, lastClaude, claudeSince, claudeAnswering, claudeTitle, claudeOwner, now);
        }
        if (claudeAnswering) {
            AddClaudeItem(claudeSince, claudeTitle, claudeOwner, now, items);
        }
    } else {
        claudeAnswering = false;
    }
}

static void ReadCaptureDevices(Json& settings, auto& mic, auto& cam, CaptureDevices& devices) {
    WorkSpan span("microphone and camera");
    if (Wanted(settings, "LiveCall") || Wanted(settings, "LivePhone") || Wanted(settings, "LivePrivacy")) {
        InUse(L"microphone", mic);
        InUse(L"webcam", cam);
        Capturing(mic, devices);
    }
}

static void CollectLiveItems(bool& acKnown, bool& wasAc, ULONGLONG& chargeShown, std::wstring& signature, ULONGLONG& now,
    Json& settings, auto& items) {
    // The focus session.
    {
        AddFocusSession(now, items);
    }

    ReadQuietMode(acKnown, wasAc, chargeShown, now, settings, items);

    AddSampleActivities(now, settings, items);

    PublishChanges(signature, items);
}

static const Json& CachedLiveSettings() {
    static std::wstring lastPath;
    static FILETIME lastWrite{};
    static DWORD lastSize = 0;
    static bool loaded = false;
    static Json cached;
    const std::wstring path = LegacyDataFolder() + L"\\settings.json";
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        if (!loaded || lastPath != path || lastSize != 0) {
            lastPath = path;
            lastWrite = {};
            lastSize = 0;
            cached = Json();
            loaded = true;
        }
        return cached;
    }
    if (!loaded || lastPath != path || lastSize != data.nFileSizeLow ||
        CompareFileTime(&lastWrite, &data.ftLastWriteTime) != 0) {
        lastPath = path;
        lastWrite = data.ftLastWriteTime;
        lastSize = data.nFileSizeLow;
        cached = Json::ReadFile(path);
        loaded = true;
    }
    return cached;
}

void RefreshMicMuted();

static void WatchSources(HRESULT& init, auto& automation, auto& lastSize, auto& speeds, bool& acKnown, bool& wasAc,
    ULONGLONG& lastClaude, ULONGLONG& claudeSince, ULONGLONG& lastDownloads, ULONGLONG& chargeShown, bool& claudeAnswering) {
    std::wstring claudeTitle;
    AppWindow claudeOwner;
    std::vector<Download> downloads;
    std::wstring signature;
    std::vector<Use> mic, cam;
    ULONGLONG lastCapture = 0;
    PollWindowScope poll;
    auto captureDevices = std::make_unique<CaptureDevices>();
    for (;;) {
        SYSTEM_POWER_STATUS sps{};
        const bool onBattery = GetSystemPowerStatus(&sps) && sps.ACLineStatus == 0;
        const int waitMs = (onBattery && signature.empty()) ? 2000 : 1000;
        {
            std::unique_lock<std::mutex> lock(gate);
            wake.wait_for(lock, std::chrono::milliseconds(waitMs), [] { return stopping; });
            if (stopping) break;
        }
        ULONGLONG now = GetTickCount64();
        Json settings = CachedLiveSettings();
        RefreshPollWindows(poll.windows);
        std::vector<Item> items;

        // Microphone / camera, and Discord's call from its microphone.
        const ULONGLONG captureEvery = (mic.empty() && cam.empty()) ? 2000 : 1000;
        if (!lastCapture || now - lastCapture >= captureEvery) {
            lastCapture = now;
            mic.clear();
            cam.clear();
            ReadCaptureDevices(settings, mic, cam, *captureDevices);
            if (!mic.empty() && SUCCEEDED(init)) RefreshMicMuted();
        }
        bool call = false;
        RememberMicrophoneUse(mic);
        AddCallActivity(settings, items, mic, call);
        CollectGameActivity(init, automation, now, settings, items);
        AddDiscordCall(init, automation, now, items, call);
        CollectClaudeActivity(init, automation, lastClaude, claudeSince, claudeAnswering, claudeTitle, claudeOwner, now, settings, items);

        CollectAssistantActivity(init, automation, lastSize, speeds, lastDownloads, downloads, now, settings, items, mic);

        if (!Wanted(settings, "LiveTransfer")) {
            std::lock_guard<std::mutex> lock(gate);
            for (auto it = appProgress.begin(); it != appProgress.end();) it = it->first == L"steam.exe" ? std::next(it) : appProgress.erase(it);
        }
        AddPrivacyIndicators(settings, items, mic, cam, call);

        CollectLiveItems(acKnown, wasAc, chargeShown, signature, now, settings, items);
    }
    captureDevices.reset();  // before its COM ends
    claudeStopKey = {};
    badgeFrame = {};
    automation = {};
    if (SUCCEEDED(init)) CoUninitialize();
}

void Work() {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Com<IUIAutomation> automation;
    std::map<std::wstring, std::pair<long long, ULONGLONG>> lastSize;  // download path → bytes, tick
    std::map<std::wstring, double> speeds;
    bool wasAc = true, acKnown = false;
    ULONGLONG chargeShown = 0, claudeSince = 0, lastClaude = 0, lastDownloads = 0;
    bool claudeAnswering = false;
    WatchSources(init, automation, lastSize, speeds, acKnown, wasAc, lastClaude, claudeSince, lastDownloads, chargeShown, claudeAnswering);
}

void Start() {
    std::lock_guard<std::mutex> lock(gate);
    if (started) return;
    started = true;
    stopping = false;
    worker = std::thread(Work);
}

}  // namespace

std::vector<Item> LiveItems() {
    Start();
    std::vector<Item> items;
    {
        std::lock_guard<std::mutex> lock(gate);
        items = current;
    }
    const auto now = GetTickCount64();
    for (auto& item : items) activity::Advance(item, now);
    return items;
}

bool CanKeepLive(Kind kind) { return kind == Kind::Buds; }
bool LiveKept(Kind kind) { return kind == Kind::Buds ? keepBuds.load() : false; }
void KeepLive(Kind kind, bool keep) {
    if (!CanKeepLive(kind)) return;
    std::atomic<bool>& flag = kind == Kind::Charging ? keepCharge : keepBuds;
    if (flag == keep) return;
    flag = keep;
    if (!keep) (kind == Kind::Charging ? letChargeGo : letBudsGo) = GetTickCount64();
    wake.notify_all();
}

void DismissLive(Kind kind) {
    if (kind == Kind::Charging) keepCharge = false;
    if (kind == Kind::Buds) keepBuds = false;
    // a test item closed is not remembered as dismissed (it would never come back): it leaves, and the
    // count in the settings goes down by one; raising it again brings it back.
    bool dummy = false;
    {
        std::lock_guard<std::mutex> lock(gate);
        for (auto it = current.begin(); it != current.end(); ++it)
            if (it->kind == kind && it->key.rfind(L"dummy|", 0) == 0) {
                dummy = true;
                current.erase(it);
                break;
            }
    }
    if (dummy) {
        dummyGone |= 1u << unsigned(kind);
        Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
        int count = std::clamp(int(settings["NowBarDummy"].Number(0)), 0, 10);
        if (count > 0) data::SetPreferenceNumber("NowBarDummy", count - 1);
        return;
    }
    std::lock_guard<std::mutex> lock(gate);
    if (kind == Kind::Focus) {
        focusLength = 0;
        current.erase(std::remove_if(current.begin(), current.end(), [](const Item& item) { return item.kind == Kind::Focus; }), current.end());
        return;
    }
    for (auto it = current.begin(); it != current.end();)
        if (it->kind == kind) {
            dismissed[kind] = it->key;
            it = current.erase(it);
        } else {
            ++it;
        }
}

void OpenLive(const activity::Item& item) {
    if (item.key.rfind(L"dummy|", 0) == 0) return;
    if (OpenPrismOverride(item)) return;
    if (OpenWorkActivity(item)) return;
    if (item.kind == Kind::Phone) {
        const auto client = item.key.rfind(L"phone:samsung|", 0) == 0 ? phone_calls::Client::Samsung : phone_calls::Client::PhoneLink;
        MediaCard::OpenApp(phone_calls::AppId(client));
        return;
    }
    OpenLive(item.kind);
}

static bool FindLiveWindow(const wchar_t*& exe) {
    struct Look {
        const wchar_t* exe;
        HWND found = nullptr;
    } look{exe};
    EnumWindows([](HWND window, LPARAM data) {
        auto* into = reinterpret_cast<Look*>(data);
        if (!IsWindowVisible(window) && !IsIconic(window)) return TRUE;
        if (GetWindow(window, GW_OWNER) || WindowTitle(window).empty()) return TRUE;
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle) return TRUE;
        wchar_t image[MAX_PATH] = L"";
        DWORD size = MAX_PATH;
        bool match = QueryFullProcessImageNameW(handle, 0, image, &size) && _wcsicmp(Leaf(image).c_str(), into->exe) == 0;
        CloseHandle(handle);
        if (!match) return TRUE;
        into->found = window;
        return FALSE;
    }, LPARAM(&look));
    if (!look.found) return false;
    if (IsIconic(look.found)) ShowWindow(look.found, SW_RESTORE);
    SetForegroundWindow(look.found);
    return true;
}

void OpenLive(Kind kind) {
    auto bring = [](const wchar_t* exe) {
        return FindLiveWindow(exe);
    };
    if (kind == Kind::Call) bring(L"Discord.exe");
    else if (kind == Kind::Claude) bring(L"claude.exe");
    else if (kind == Kind::Phone) bring(L"PhoneExperienceHost.exe");
    else if (kind == Kind::Steam) ShellExecuteW(nullptr, L"open", L"steam://open/downloads", nullptr, nullptr, SW_SHOWNORMAL);
    else if (kind == Kind::Quiet) {
        std::function<void()> off;
        {
            std::lock_guard<std::mutex> lock(gate);
            off = quietSwitch;
        }
        if (off) off();
    }
    else if (kind == Kind::Transfer) {
        HWND copy = FindWindowW(L"OperationStatusWindow", nullptr);
        if (copy && IsWindowVisible(copy)) SetForegroundWindow(copy);
        else ShellExecuteW(nullptr, L"open", L"shell:Downloads", nullptr, nullptr, SW_SHOWNORMAL);
    }
}

namespace {

HWND DiscordWindow() {
    if (pollWindows) {
        for (const auto& entry : *pollWindows) {
            if (!entry.unowned || entry.title.empty()) continue;
            if (wcsncmp(entry.className, L"Chrome_WidgetWin", 16) != 0) continue;
            if (_wcsicmp(entry.leafExe.c_str(), L"Discord.exe") != 0) continue;
            return entry.handle;
        }
        return nullptr;
    }
    struct Look {
        HWND found = nullptr;
    } look;
    EnumWindows([](HWND window, LPARAM data) {
        if (GetWindow(window, GW_OWNER) || WindowTitle(window).empty()) return TRUE;
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle) return TRUE;
        wchar_t image[MAX_PATH] = L"";
        DWORD size = MAX_PATH;
        bool discord = QueryFullProcessImageNameW(handle, 0, image, &size) && _wcsicmp(Leaf(image).c_str(), L"Discord.exe") == 0;
        CloseHandle(handle);
        if (!discord) return TRUE;
        wchar_t kind[64] = L"";
        GetClassNameW(window, kind, 64);
        if (wcsncmp(kind, L"Chrome_WidgetWin", 16) != 0) return TRUE;
        reinterpret_cast<Look*>(data)->found = window;
        return FALSE;
    }, LPARAM(&look));
    return look.found;
}

// Presses the first button in Discord's window whose name starts with one of `names` (case ignored).
// which of Discord's controls is which. Its microphone and headset keys are switches (check boxes to
// UI Automation, not buttons), and in Korean the microphone one is just "음소거" — the old search only looked at
// buttons named "마이크 음소거", found nothing and sent the shortcut keys (bringing Discord forward).
bool DiscordDeafenName(const std::wstring& text) {
    return text.rfind(L"헤드셋", 0) == 0 || text.find(L"deafen") != std::wstring::npos || text.find(L"스피커 음소거") != std::wstring::npos;
}
bool DiscordMuteName(const std::wstring& text) {
    if (DiscordDeafenName(text)) return false;
    return text.rfind(L"음소거", 0) == 0 || text.rfind(L"마이크", 0) == 0 || text.rfind(L"mute", 0) == 0 || text.rfind(L"unmute", 0) == 0;
}

static bool FindDiscordAction(auto& match, auto& found) {
    int count = 0;
    found->get_Length(&count);
    std::string seen;
    for (int i = 0; i < count && i < 2000; ++i) {
        Com<IUIAutomationElement> element;
        if (FAILED(found->GetElement(i, element.Put())) || !element) continue;
        BSTR name = nullptr;
        if (FAILED(element->get_CachedName(&name)) || !name) continue;
        std::wstring text = Lower(name);
        SysFreeString(name);
        if (text.empty()) continue;
        if (text.find(L"음소거") != std::wstring::npos || text.find(L"마이크") != std::wstring::npos || text.find(L"헤드셋") != std::wstring::npos ||
            text.find(L"mute") != std::wstring::npos || text.find(L"deafen") != std::wstring::npos || text.find(L"연결") != std::wstring::npos)
            seen += (seen.empty() ? "" : " | ") + Utf8(text);
        if (!match(text)) continue;
        Com<IUIAutomationInvokePattern> invoke;
        Com<IUIAutomationTogglePattern> toggle;
        if (SUCCEEDED(element->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern), invoke.PutVoid())) && invoke &&
            SUCCEEDED(invoke->Invoke())) {
            Log("live", "Discord button pressed: " + Utf8(text));
            return true;
        }
        if (SUCCEEDED(element->GetCurrentPatternAs(UIA_TogglePatternId, __uuidof(IUIAutomationTogglePattern), toggle.PutVoid())) && toggle &&
            SUCCEEDED(toggle->Toggle())) {
            Log("live", "Discord switch toggled: " + Utf8(text));
            return true;
        }
    }
    // Written down, so the names Discord really uses can be matched.
    Log("live", "Discord control not found among: " + (seen.empty() ? std::string("(none)") : seen));
    return false;
}

bool DiscordButton(const std::function<bool(const std::wstring&)>& match) {
    HWND window = DiscordWindow();
    if (!window) return false;
    auto automation = CreateAutomationClient();
    if (!automation)
        return false;
    Com<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(window, root.Put())) || !root) return false;
    VARIANT button, check;
    VariantInit(&button);
    VariantInit(&check);
    button.vt = check.vt = VT_I4;
    button.lVal = UIA_ButtonControlTypeId;
    check.lVal = UIA_CheckBoxControlTypeId;
    Com<IUIAutomationCondition> buttons, checks, either;
    Com<IUIAutomationCacheRequest> cache;
    Com<IUIAutomationElementArray> found;
    if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, button, buttons.Put())) ||
        FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, check, checks.Put())) ||
        FAILED(automation->CreateOrCondition(buttons.Get(), checks.Get(), either.Put())) || FAILED(automation->CreateCacheRequest(cache.Put())))
        return false;
    cache->AddProperty(UIA_NamePropertyId);
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, either.Get(), cache.Get(), found.Put())) || !found) return false;
    return FindDiscordAction(match, found);
}

void DiscordKeys(WORD key) {
    HWND window = DiscordWindow();
    if (!window) return;
    HWND before = GetForegroundWindow();
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
    Sleep(120);
    if (!IsWindow(window) || GetForegroundWindow() != window) {
        Log("live", "Discord shortcut cancelled: target is not foreground");
        return;
    }
    INPUT inputs[6]{};
    WORD keys[3] = {VK_CONTROL, VK_SHIFT, key};
    for (int i = 0; i < 3; ++i) {
        inputs[i].type = INPUT_KEYBOARD;
        inputs[i].ki.wVk = keys[i];
        inputs[5 - i].type = INPUT_KEYBOARD;
        inputs[5 - i].ki.wVk = keys[i];
        inputs[5 - i].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    SendInput(6, inputs, sizeof(INPUT));
    Sleep(80);
    if (before && before != window && GetForegroundWindow() == window) SetForegroundWindow(before);
    Log("live", "Discord keys sent");
}

Com<IAudioEndpointVolume> MicrophoneVolume() {
    Com<IMMDeviceEnumerator> devices;
    Com<IMMDevice> device;
    Com<IAudioEndpointVolume> volume;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator), devices.PutVoid())) &&
        SUCCEEDED(devices->GetDefaultAudioEndpoint(eCapture, eCommunications, device.Put())))
        device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr, volume.PutVoid());
    return volume;
}

void RefreshMicMuted() {
    BOOL muted = FALSE;
    Com<IAudioEndpointVolume> volume = MicrophoneVolume();
    if (volume && SUCCEEDED(volume->GetMute(&muted))) {
        micMuted.store(muted != FALSE, std::memory_order_relaxed);
    }
}

const wchar_t* kCameraConsent = L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\webcam";

}  // namespace

bool MicrophoneMuted() {
    // Updated on the LiveSources worker and after toggling mute so UI paints never run COM calls.
    return micMuted.load(std::memory_order_relaxed);
}

bool DiscordMuted() { return discordMuted; }
bool DiscordDeafened() { return discordDeafened; }

bool CameraBlocked() {
    wchar_t value[16] = L"";
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kCameraConsent, L"Value", RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) return false;
    return _wcsicmp(value, L"Deny") == 0;
}

static void DispatchLiveAction(auto& action) {
    switch (action) {
    case LiveAction::DiscordMute:
        if (!DiscordButton(DiscordMuteName)) DiscordKeys('M');
        break;
    case LiveAction::DiscordDeafen:
        if (!DiscordButton(DiscordDeafenName)) DiscordKeys('D');
        break;
    case LiveAction::DiscordLeave:
        if (!DiscordButton(DisconnectControl))
            Log("live", "Discord disconnect button not found");
        break;
    case LiveAction::Microphone: {
        Com<IAudioEndpointVolume> volume = MicrophoneVolume();
        BOOL muted = FALSE;
        if (volume && SUCCEEDED(volume->GetMute(&muted))) {
            const BOOL nextMuted = !muted;
            if (SUCCEEDED(volume->SetMute(nextMuted, nullptr))) {
                micMuted.store(nextMuted != FALSE, std::memory_order_relaxed);
                Log("live", muted ? "microphone unmuted" : "microphone muted");
            }
        }
        break;
    }
    case LiveAction::Camera: {
        bool blocked = CameraBlocked();
        const wchar_t* next = blocked ? L"Allow" : L"Deny";
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kCameraConsent, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
            RegSetValueExW(key, L"Value", 0, REG_SZ, reinterpret_cast<const BYTE*>(next), DWORD((wcslen(next) + 1) * sizeof(wchar_t)));
            RegCloseKey(key);
            Log("live", blocked ? "camera allowed" : "camera denied");
        }
        break;
    }
    }
}

void RunLive(LiveAction action) {
    {
        std::lock_guard<std::mutex> lock(gate);
        if (stopping) {
            return;
        }
    }
    background::Run("LiveSources.Action", [action] {
        const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DispatchLiveAction(action);
        if (SUCCEEDED(init)) CoUninitialize();
        activity::LiveChanged();
    });
}

void NoteAttention(HWND window) {
    if (!window) return;
    NoteAssistantAttention(window);
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return;
    wchar_t image[MAX_PATH] = L"";
    DWORD size = MAX_PATH;
    bool claude = QueryFullProcessImageNameW(handle, 0, image, &size) && _wcsicmp(Leaf(image).c_str(), L"claude.exe") == 0;
    CloseHandle(handle);
    if (claude) claudeSignal = GetTickCount64();
}

void NoteNotification(const std::wstring& appId) {
    NoteAssistantNotification(appId);
    std::wstring id = Lower(appId);
    if (id.find(L"claude") != std::wstring::npos && id.find(L"yourphone") == std::wstring::npos) claudeSignal = GetTickCount64();
}

bool AppAlert(const std::wstring& appId) {
    std::lock_guard<std::mutex> lock(gate);
    for (const auto& entry : appAlerts)
        if (entry.second && _wcsicmp(entry.first.c_str(), appId.c_str()) == 0) return true;
    return false;
}

double AppProgress(const std::wstring& program) {
    std::lock_guard<std::mutex> lock(gate);
    auto found = appProgress.find(program);
    if (found != appProgress.end()) return found->second;
    return AssistantIndeterminate(program) ? -2 : -1;
}

void StartFocus(int minutes) {
    {
        std::lock_guard<std::mutex> lock(gate);
        focusStart = GetTickCount64();
        focusLength = ULONGLONG(std::clamp(minutes, 1, 240)) * 60000;
    }
    Start();
    wake.notify_all();
}

void EndFocus() { DismissLive(Kind::Focus); }

bool FocusRunning() {
    std::lock_guard<std::mutex> lock(gate);
    return focusLength != 0;
}

void StopLive() {
    {
        std::lock_guard<std::mutex> lock(gate);
        if (!started) {
            StopPrismOverride();
            return;
        }
        stopping = true;
    }
    wake.notify_all();
    if (worker.joinable()) worker.join();
    // Clear the Prism override cache only after the worker thread has stopped accessing it.
    StopPrismOverride();
    std::lock_guard<std::mutex> lock(gate);
    started = false;
    stopping = false;
    current.clear();
}

}  // namespace custom
}  // namespace otb
