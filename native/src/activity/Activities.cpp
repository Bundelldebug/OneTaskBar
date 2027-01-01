#include "activity/Activities.h"
#include "activity/OrielActivities.h"
#include "custom/LiveSources.h"

#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <thread>

#include "activity/ClockApp.h"
#include "activity/ClockCommand.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/AppWindows.h"
#include "shell/Pins.h"
#include "ui/BudsSymbol.h"
#include "ui/Loc.h"

namespace otb {
namespace activity {
namespace {

constexpr UINT kScanMessage = WM_APP + 1;
constexpr UINT kLiveMessage = WM_APP + 2;

// UTC, in 100 ns units, as the Clock app and the file times are.
long long Now() {
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    return (long long)(time.dwHighDateTime) << 32 | time.dwLowDateTime;
}
double Since(long long at) { return double(Now() - at) / 1e7; }

struct Recording {
    bool active = false;
    std::wstring file;
    long long started = 0;
};

struct Model {
    clock_app::State clock;
    Recording recording;
    // What was taken off the bar: the start and the value it had then.
    long long hiddenTimer[2] = {-1, -1}, hiddenWatch[2] = {-1, -1};
    bool probing = false;
    // a fixture took over (Probe was called): the PC's own live sources (a Claude answer, a call...) stay out of its scenes.
    bool fixture = false;
    std::vector<Item> live;  // the fixture's own
};

Model model;
std::vector<HWND> watchers;
HWND host = nullptr;
std::atomic<HWND> liveHost{nullptr};
bool loaded = false;
std::wstring commanding, failedCommand;
ULONGLONG clockOverride = 0;

std::thread scanner;
HANDLE stop = nullptr;
std::mutex gate;
Recording found;  // the scanner's answers, under `gate`
clock_app::State clockFound;
// A way out that skipped Shutdown (a test mode) must still end the scanner before the program tears down.
struct Joiner {
    ~Joiner() {
        if (stop) SetEvent(stop);
        if (scanner.joinable()) scanner.join();
    }
} joiner;

std::wstring Environment(const wchar_t* name) {
    wchar_t value[32768];
    DWORD length = GetEnvironmentVariableW(name, value, 32768);
    return length > 0 && length < 32768 ? std::wstring(value, length) : std::wstring();
}

bool Same(const clock_app::State& a, const clock_app::State& b) {
    return a.timer == b.timer && a.timerRunning == b.timerRunning && a.duration == b.duration && a.remaining == b.remaining &&
           a.timerStart == b.timerStart && a.timerId == b.timerId && a.timerName == b.timerName && a.watch == b.watch && a.watchRunning == b.watchRunning && a.elapsed == b.elapsed &&
           a.watchStart == b.watchStart && a.alarmsRead == b.alarmsRead && a.enabledAlarms == b.enabledAlarms;
}

double TimerLeft() {
    const clock_app::State& clock = model.clock;
    double left = double(clock.remaining > 0 ? clock.remaining : clock.duration) / 1e7;
    return clock.timerRunning ? left - Since(clock.timerStart) : left;
}
double WatchElapsed() { return double(model.clock.elapsed) / 1e7 + (model.clock.watchRunning ? Since(model.clock.watchStart) : 0); }

void Tell() {
    for (HWND window : watchers) PostMessageW(window, kChangedMessage, 0, 0);
}

// --- Screen recordings: a video file that a recorder still holds open for writing. ---

struct Folder {
    std::wstring path;
    bool subtree;     // watch below it (the Snipping Tool makes its folder only when it records)
    std::wstring in;  // the folder under `path` to look in, empty: `path` itself
    bool dated;       // only names a recorder dates itself (OBS: "2026-11-30 12-00-00.mkv")
    int deeper = 0;   // folders below it that hold recordings too (ShareX's dated subfolders)
};

// ShareX records into its screenshots folder: its own default, or the one set in its configuration.
std::wstring ShareXFolder(const std::wstring& documents) {
    Json config = Json::ReadFile(documents + L"\\ShareX\\ApplicationConfig.json");
    if (!config["UseCustomScreenshotsPath"].Bool(false)) return documents + L"\\ShareX\\Screenshots";
    std::wstring path = config["CustomScreenshotsPath"].String();
    auto replace = [&path](const wchar_t* name, REFKNOWNFOLDERID id) {
        size_t at = path.find(name);
        if (at == std::wstring::npos) return;
        PWSTR folder = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &folder))) path.replace(at, wcslen(name), folder);
        CoTaskMemFree(folder);
    };
    replace(L"%Desktop%", FOLDERID_Desktop);
    replace(L"%Documents%", FOLDERID_Documents);
    replace(L"%MyDocuments%", FOLDERID_Documents);
    replace(L"%MyVideos%", FOLDERID_Videos);
    replace(L"%MyPictures%", FOLDERID_Pictures);
    wchar_t expanded[32768];
    DWORD length = ExpandEnvironmentStringsW(path.c_str(), expanded, 32768);
    return length > 1 && length <= 32768 ? std::wstring(expanded) : path;
}

std::vector<Folder> Folders() {
    std::wstring override_ = Environment(L"ONETASKBAR_RECORDINGS_FOLDER");
    if (!override_.empty()) return {Folder{override_, false, L"", false}};
    std::vector<Folder> folders;
    auto known = [](REFKNOWNFOLDERID id) {
        PWSTR path = nullptr;
        std::wstring result;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) result = path;
        CoTaskMemFree(path);
        return result;
    };
    std::wstring videos = known(FOLDERID_Videos), local = known(FOLDERID_LocalAppData);
    if (!videos.empty()) {
        folders.push_back({videos + L"\\Captures", false, L"", false});
        folders.push_back({videos + L"\\Screen Recordings", false, L"", false});
        folders.push_back({videos, false, L"", true});
    }
    if (!local.empty()) folders.push_back({local + L"\\Packages\\Microsoft.ScreenSketch_8wekyb3d8bbwe\\TempState", true, L"Recordings", false});
    std::wstring documents = known(FOLDERID_Documents);
    if (!documents.empty() && GetFileAttributesW((documents + L"\\ShareX").c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::wstring sharex = ShareXFolder(documents);
        if (!sharex.empty()) folders.push_back({sharex, true, L"", false, 2});
    }
    return folders;
}

bool Video(const std::wstring& name) {
    size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    const wchar_t* end = name.c_str() + dot;
    for (const wchar_t* known : {L".mp4", L".mkv", L".mov", L".webm", L".flv"})
        if (_wcsicmp(end, known) == 0) return true;
    return false;
}

bool Dated(const std::wstring& name) {
    return name.size() > 19 && iswdigit(name[0]) && iswdigit(name[3]) && name[4] == L'-' && name[7] == L'-' && name[13] == L'-' && name[16] == L'-';
}

bool Held(const std::wstring& path) {
    // Refused with a sharing violation only while someone has it open for writing.
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
        return false;
    }
    return GetLastError() == ERROR_SHARING_VIOLATION;
}

void Look(const std::wstring& path, bool dated, int deeper, Recording& newest) {
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((path + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = data.cFileName;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (deeper > 0 && name != L"." && name != L"..") Look(path + L"\\" + name, dated, deeper - 1, newest);
            continue;
        }
        if (!Video(name) || (dated && !Dated(name))) continue;
        long long created = (long long)(data.ftCreationTime.dwHighDateTime) << 32 | data.ftCreationTime.dwLowDateTime;
        // Old files are never a running recording; skipping them spares the open.
        if (Since(created) > 24 * 3600 || (newest.active && created < newest.started)) continue;
        if (Held(path + L"\\" + name)) newest = Recording{true, path + L"\\" + name, created};
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

Recording Scan(const std::vector<Folder>& folders) {
    Recording newest;
    for (const auto& folder : folders)
        Look(folder.in.empty() ? folder.path : folder.path + L"\\" + folder.in, folder.dated, folder.deeper, newest);
    return newest;
}

static void PollActivityClock(const std::wstring& clockFile, auto& clock, ULONGLONG& read, bool& first, bool& changed) {
    clock_app::State next = clock;
    ULONGLONG began = GetTickCount64();
    bool opened = clock_app::Read(clockFile, next);
    read = GetTickCount64();
    if (first) Log("activity", std::string("clock ") + (opened ? "read in " + std::to_string(read - began) + " ms" : "not readable"));
    changed = changed || !Same(next, clock);
    clock = next;
}

static void WaitForActivityChange(HWND& target, auto& folders, auto& handles, const std::wstring& clockFile,
    size_t& clockHandle, auto& last, auto& clock) {
    ULONGLONG scanned = 0, read = 0;
    bool first = true;
    while (true) {
        // A change in a folder wakes it. The hive is written back late, so the clock is also looked at on its own: every
        // 2 s while something of it shows, else every 6 s. A running recording is looked at every second.
        DWORD wait = last.active ? 1000 : clockFile.empty() ? INFINITE : clock.timer || clock.watch ? 2000 : 6000;
        DWORD result = first ? WAIT_TIMEOUT : WaitForMultipleObjects(DWORD(handles.size()), handles.data(), FALSE, wait);
        if (result == WAIT_OBJECT_0 || result == WAIT_FAILED) break;
        bool recordings = first || (result == WAIT_TIMEOUT && last.active);
        if (result > WAIT_OBJECT_0 && result < WAIT_OBJECT_0 + handles.size()) {
            FindNextChangeNotification(handles[result - WAIT_OBJECT_0]);
            recordings = result - WAIT_OBJECT_0 != clockHandle;
            // A recorder writes several times a second: at most two looks a second.
            ULONGLONG since = GetTickCount64() - scanned;
            if (recordings && since < 500 && WaitForSingleObject(stop, DWORD(500 - since)) == WAIT_OBJECT_0) break;
        }
        bool changed = false;
        if (recordings) {
            Recording next = Scan(folders);
            scanned = GetTickCount64();
            changed = next.active != last.active || next.file != last.file;
            last = next;
        }
        if (!clockFile.empty() && (first || GetTickCount64() - read >= 1500)) {
            PollActivityClock(clockFile, clock, read, first, changed);
        }
        first = false;
        if (!changed) continue;
        {
            std::lock_guard<std::mutex> lock(gate);
            found = last;
            clockFound = clock;
        }
        PostMessageW(target, kScanMessage, 0, 0);
    }
    for (size_t i = 1; i < handles.size(); ++i) FindCloseChangeNotification(handles[i]);
}

void Watching(HWND target) {
    std::vector<Folder> folders = Folders();
    std::vector<HANDLE> handles{stop};
    constexpr DWORD kNames = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
    for (const auto& folder : folders) {
        HANDLE change = FindFirstChangeNotificationW(folder.path.c_str(), folder.subtree, kNames);
        if (change != INVALID_HANDLE_VALUE) handles.push_back(change);
    }
    Log("activity", "watching " + std::to_string(handles.size() - 1) + " of " + std::to_string(folders.size()) + " recording folders");
    // The Clock app's settings folder, last of the handles.
    const std::wstring clockFile = clock_app::File();
    size_t clockHandle = 0;
    size_t slash = clockFile.rfind(L'\\');
    if (slash != std::wstring::npos) {
        HANDLE change = FindFirstChangeNotificationW(clockFile.substr(0, slash).c_str(), FALSE, FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (change != INVALID_HANDLE_VALUE) {
            clockHandle = handles.size();
            handles.push_back(change);
        }
    }
    Recording last;
    clock_app::State clock;
    WaitForActivityChange(target, folders, handles, clockFile, clockHandle, last, clock);
}

static void HandleClockUpdate() {
    clock_command::Result done;
    if (!clock_command::Take(done)) return;
    const bool same = done.target.stopwatch || done.target.id == model.clock.timerId;
    if (done.ok && same) {
        auto& clock = model.clock;
        const auto action = done.action;
        if (done.target.stopwatch) {
            if (action == clock_controls::Action::Reset) clock.watch = clock.watchRunning = false;
            else if (action == clock_controls::Action::Pause) {
                clock.elapsed = (long long)(WatchElapsed() * 1e7);
                clock.watchStart = 0;
                clock.watchRunning = false;
            } else if (action == clock_controls::Action::Resume) {
                clock.watchStart = Now();
                clock.watchRunning = true;
            }
        } else if (action == clock_controls::Action::Reset) clock.timer = clock.timerRunning = false;
        else if (action == clock_controls::Action::Pause) {
            clock.remaining = (long long)(TimerLeft() * 1e7);
            clock.timerStart = 0;
            clock.timerRunning = false;
        } else if (action == clock_controls::Action::Resume) {
            clock.timerStart = Now();
            clock.timerRunning = true;
        }
        clockOverride = GetTickCount64() + 3000;
        SetTimer(host, 1, 3100, nullptr);
    }
    failedCommand = done.ok ? L"" : commanding;
    commanding.clear();
    Tell();
    return;
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_TIMER && w == 2) {
        KillTimer(window, 2);
        ExpireNotifications();
        return 0;
    }
    if (message == kLiveMessage) {
        Tell();
        return 0;
    }
    if (message == WM_TIMER && w == 1) {
        KillTimer(window, 1);
        clockOverride = 0;
        if (!model.probing) {
            std::lock_guard<std::mutex> lock(gate);
            model.clock = clockFound;
        }
        Tell();
        return 0;
    }
    if (message == clock_command::kResult) {
        HandleClockUpdate();
        return 0;
    }
    if (message == kScanMessage) {
        bool was = model.recording.active;
        {
            std::lock_guard<std::mutex> lock(gate);
            model.recording = found;
            if (!model.probing && GetTickCount64() >= clockOverride) model.clock = clockFound;
        }
        if (was != model.recording.active)
            Log("activity", model.recording.active ? "recording " + Narrow(model.recording.file) : "recording ended");
        Tell();
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

void Start() {
    if (loaded) return;
    loaded = true;
    WNDCLASSW type{};
    type.lpfnWndProc = Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.Activities";
    RegisterClassW(&type);
    host = CreateWindowExW(0, type.lpszClassName, L"One TaskBar · activities", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    liveHost = host;
    stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    scanner = std::thread(Watching, host);
}

}  // namespace

void Watch(HWND window) {
    Start();
    if (std::find(watchers.begin(), watchers.end(), window) == watchers.end()) watchers.push_back(window);
}

void Unwatch(HWND window) { watchers.erase(std::remove(watchers.begin(), watchers.end(), window), watchers.end()); }

std::vector<Item> List() {
    Start();
    std::vector<Item> items;
    const clock_app::State& clock = model.clock;
    if (model.recording.active) items.push_back(Item{Kind::Recording, true, std::max(0.0, Since(model.recording.started)), 0, model.recording.file});
    bool hidden = model.hiddenTimer[0] == clock.timerStart && model.hiddenTimer[1] == clock.remaining;
    if (clock.timer && !hidden && TimerLeft() > 0) {
        Item item{Kind::Timer, clock.timerRunning, TimerLeft(), double(clock.duration) / 1e7, L""};
        if (!clock.timerId.empty()) item.key = L"clock:timer:" + clock.timerId;
        item.label = clock.timerName;
        items.push_back(std::move(item));
    }
    hidden = model.hiddenWatch[0] == clock.watchStart && model.hiddenWatch[1] == clock.elapsed;
    if (clock.watch && !hidden) items.push_back(Item{Kind::Stopwatch, clock.watchRunning, std::max(0.0, WatchElapsed()), 0, L""});
    const auto external = NotificationItems();
    items.insert(items.end(), external.begin(), external.end());
    // this app's own (a sign-in code, the stash, a countdown): empty unless something put them there.
    {
        auto own = oriel::Items();
        items.insert(items.end(), own.begin(), own.end());
    }
    for (auto item : model.live) {
        Advance(item, GetTickCount64());
        items.push_back(std::move(item));
    }
    // the live sources, already in Kind order.
    if (!model.probing && !model.fixture) {
        const bool budsNotice = std::any_of(external.begin(), external.end(), [](const auto& item) { return item.kind == Kind::Buds; });
        for (auto& item : custom::LiveItems()) {
            if (budsNotice && item.kind == Kind::Buds && IsBudsName(item.title)) continue;
            if (item.kind == Kind::GalaxyConnect || item.kind == Kind::QuickShare || item.kind == Kind::InternetHelper) {
                const bool notified = std::any_of(external.begin(), external.end(), [&](const auto& notice) {
                    return notice.kind == item.kind;
                });
                if (notified) continue;
            }
            items.push_back(std::move(item));
        }
    }
    return items;
}

void Advance(Item& item, ULONGLONG now) {
    if (!item.counts || !item.running || now <= item.measured) return;
    item.seconds = std::max(0.0, item.seconds + item.counts * double(now - item.measured) / 1000);
    item.measured = now;
    if (item.wording) item.detail = item.wording(item.seconds);
    if (item.counts < 0 && item.total > 0) item.progress = 1 - item.seconds / item.total;
}

UINT NextLook(const Item* items, size_t count) {
    // A moment past the change, so that the look sees the new second.
    constexpr double kPast = 5;
    UINT next = 0;
    for (size_t i = 0; i < count; ++i) {
        const Item& item = items[i];
        if (!item.running) continue;
        int counts = item.counts;
        if (item.kind == Kind::Stopwatch || item.kind == Kind::Recording) counts = 1;
        else if (item.kind == Kind::Timer || item.kind == Kind::Countdown || item.kind == Kind::LoginCode) counts = -1;
        const double part = item.seconds - std::floor(item.seconds);
        const UINT wait = counts ? UINT(std::ceil((counts > 0 ? 1 - part : part) * 1000 + kPast)) : kUsualLook;
        next = next ? std::min(next, wait) : wait;
    }
    return next ? std::max<UINT>(next, USER_TIMER_MINIMUM) : 0;
}

bool Any() { return !List().empty(); }
void NotifyChanged() { Tell(); }
void ArmNotificationExpiry(ULONGLONG deadline) {
    if (!deadline) {
        if (host) KillTimer(host, 2);
        return;
    }
    Start();
    const auto now = GetTickCount64();
    SetTimer(host, 2, UINT(std::clamp<ULONGLONG>(deadline > now ? deadline - now : 1, 1, 60000)), nullptr);
}
std::wstring Key(const Item& item) { return item.key.empty() ? L"native:" + std::to_wstring(int(item.kind)) : item.key; }

void OpenClock() { clock_app::Open(); }
std::wstring AlarmSummary() {
    const auto& alarms=model.clock.enabledAlarms;
    if(!model.clock.alarmsRead)return loc::Say(L"시계 열기",L"Open Clock",L"時計を開く",L"打开时钟");
    if(alarms.empty())return loc::Say(L"켜진 알람 없음",L"No enabled alarms",L"有効なアラームなし",L"没有启用的闹钟");
    if(alarms.size()>1)return std::to_wstring(alarms.size())+
        loc::Say(L"개 켜짐",L" enabled",L" 件有効",L" 个已启用");
    SYSTEMTIME time{};GetLocalTime(&time);
    time.wHour=WORD(alarms.front().hour);time.wMinute=WORD(alarms.front().minute);
    wchar_t result[64]{};
    if(!GetTimeFormatEx(loc::Locale(),TIME_NOSECONDS,&time,nullptr,result,ARRAYSIZE(result)))
        return loc::Say(L"알람 1개 켜짐",L"1 enabled alarm",L"アラーム1件有効",L"1 个闹钟已启用");
    return result;
}
bool Busy(const Item& item) { return Key(item) == commanding; }
bool Failed(const Item& item) { return Key(item) == failedCommand; }
bool ControlItem(const Item& item, Control action) {
    if ((item.kind != Kind::Timer && item.kind != Kind::Stopwatch) || !commanding.empty()) return false;
    clock_controls::Target target;
    target.stopwatch = item.kind == Kind::Stopwatch;
    target.id = target.stopwatch ? L"" : model.clock.timerId;
    target.label = item.label;
    target.seconds = item.seconds;
    auto command = action == Control::Reset ? clock_controls::Action::Reset : action == Control::Lap ? clock_controls::Action::Lap :
                   item.running ? clock_controls::Action::Pause : clock_controls::Action::Resume;
    if (!clock_command::Submit(host, target, command)) return false;
    commanding = Key(item);
    failedCommand.clear();
    Tell();
    return true;
}

void LiveChanged() {
    if (auto target = liveHost.load()) {
        PostMessageW(target, kLiveMessage, 0, 0);
    }
}

void Dismiss(Kind kind) {
    if (Live(kind)) {
        custom::DismissLive(kind);
        Tell();
        return;
    }
    if (kind == Kind::Timer) {
        model.hiddenTimer[0] = model.clock.timerStart;
        model.hiddenTimer[1] = model.clock.remaining;
    } else if (kind == Kind::Stopwatch) {
        model.hiddenWatch[0] = model.clock.watchStart;
        model.hiddenWatch[1] = model.clock.elapsed;
    } else {
        return;
    }
    Tell();
}

void Probe(bool show) {
    Start();
    model.probing = show;
    model.fixture = true;
    model.clock = clock_app::State();
    model.hiddenTimer[0] = model.hiddenWatch[0] = -1;
    if (show) {
        model.clock.timer = model.clock.timerRunning = model.clock.watch = model.clock.watchRunning = true;
        model.clock.duration = 300ll * 10000000;
        model.clock.timerStart = model.clock.watchStart = Now();
    }
    Tell();
}

void ProbeLive(std::vector<Item> items) {
    model.live = std::move(items);
    Tell();
}

// The running ShareX takes its start/stop recording task from a second start and ends what it records.
bool StopShareX() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    bool asked = false;
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !asked; more = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"ShareX.exe") != 0) continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        wchar_t path[MAX_PATH];
        DWORD length = MAX_PATH;
        if (process && QueryFullProcessImageNameW(process, 0, path, &length))
            asked = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", path, L"-ScreenRecorder", nullptr, SW_SHOWNOACTIVATE)) > 32;
        if (process) CloseHandle(process);
    }
    CloseHandle(snapshot);
    return asked;
}

static void FindRecordingWindow(std::wstring& file) {
    // ShareX, if it is what records: its start/stop task ends the running recording.
    std::wstring sharex = Environment(L"ONETASKBAR_RECORDINGS_FOLDER");
    PWSTR documents = nullptr;
    if (sharex.empty() && SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) sharex = ShareXFolder(documents);
    CoTaskMemFree(documents);
    CharLowerBuffW(sharex.data(), DWORD(sharex.size()));
    if (!sharex.empty() && file.rfind(sharex + L"\\", 0) == 0 && StopShareX()) return;
    // No outside stop for the Snipping Tool or others: their window comes forward.
    const wchar_t* program = file.find(L"screensketch") != std::wstring::npos || file.find(L"screen recordings") != std::wstring::npos ? L"SnippingTool.exe" : L"obs64.exe";
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W entry{sizeof(entry)};
    std::vector<DWORD> processes;
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        if (_wcsicmp(entry.szExeFile, program) == 0) processes.push_back(entry.th32ProcessID);
    CloseHandle(snapshot);
    struct Search {
        const std::vector<DWORD>* processes;
        HWND window;
    } search{&processes, nullptr};
    EnumWindows(
        [](HWND window, LPARAM l) -> BOOL {
            auto* search = reinterpret_cast<Search*>(l);
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            if (!IsWindowVisible(window) || WindowTitle(window).empty() ||
                std::find(search->processes->begin(), search->processes->end(), process) == search->processes->end())
                return TRUE;
            search->window = window;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&search));
    if (!search.window) return;
    if (IsIconic(search.window)) ShowWindow(search.window, SW_RESTORE);
    SetForegroundWindow(search.window);
}

void StopRecording() {
    if (!model.recording.active) return;
    std::wstring file = model.recording.file;
    CharLowerBuffW(file.data(), DWORD(file.size()));
    if (file.find(L"\\captures\\") != std::wstring::npos) {
        // Game Bar's own start / stop shortcut.
        INPUT keys[6]{};
        const WORD codes[3] = {VK_LWIN, VK_MENU, 'R'};
        for (int i = 0; i < 6; ++i) {
            keys[i].type = INPUT_KEYBOARD;
            keys[i].ki.wVk = codes[i < 3 ? i : 5 - i];
            keys[i].ki.dwFlags = i < 3 ? 0 : KEYEVENTF_KEYUP;
        }
        SendInput(6, keys, sizeof(INPUT));
        return;
    }
    return FindRecordingWindow(file);
}

std::wstring Text(const Item& item, bool tenths) {
    if (item.notice) {
        if (item.notice->live.progress >= 0) return std::to_wstring(int(std::lround(item.notice->live.progress * 100))) + L"%";
        return item.notice->live.status.empty() ? item.notice->title : item.notice->live.status;
    }
    if (Live(item.kind)) return item.detail;
    // A countdown shows the second it is in (4:59.2 reads 5:00).
    double value = item.kind == Kind::Timer ? std::ceil(item.seconds - .001) : item.seconds;
    long long whole = (long long)value;
    wchar_t text[32];
    long long hours = whole / 3600, minutes = whole / 60 % 60, seconds = whole % 60;
    if (hours > 0) swprintf(text, 32, L"%lld:%02lld:%02lld", hours, minutes, seconds);
    else if (tenths) swprintf(text, 32, L"%02lld:%02lld.%d", minutes, seconds, int(value * 10) % 10);
    else swprintf(text, 32, L"%02lld:%02lld", minutes, seconds);
    return text;
}

std::wstring Title(Kind kind) {
    switch (kind) {
    case Kind::Timer: return L"타이머";
    case Kind::Stopwatch: return L"스톱워치";
    case Kind::Recording: return L"화면 녹화";
    case Kind::External: return L"라이브 알림";
    case Kind::Call: return L"디스코드 통화 중";
    case Kind::Phone: return L"전화 통화 중";
    case Kind::Steam: return L"스팀 다운로드";
    case Kind::Claude: return L"Claude";
    case Kind::Antigravity: return L"Antigravity";
    case Kind::ChatGPT: return L"ChatGPT";
    case Kind::Gemini: return L"Gemini";
    case Kind::Strata: return L"Strata";
    case Kind::LMStudio: return L"LM Studio";
    case Kind::OpenCode: return L"OpenCode";
    case Kind::GalaxyConnect: return L"갤럭시 커넥트";
    case Kind::QuickShare: return L"퀵 쉐어";
    case Kind::InternetHelper: return L"Samsung Browser Helper";
    case Kind::PrismOverride: return L"Prism";
    case Kind::Bixby: return L"빅스비";
    case Kind::LoginCode: return L"로그인 코드";
    case Kind::Stash: return L"보관함";
    case Kind::Countdown: return L"타이머";
    case Kind::Transfer: return L"전송 중";
    case Kind::Privacy: return L"마이크 사용 중";
    case Kind::Focus: return L"집중 세션";
    case Kind::Charging: return L"충전 중";
    case Kind::Buds: return L"블루투스 연결됨";
    case Kind::Quiet: return L"방해 금지";
    }
    return L"";
}

const char* Glyph(Kind kind) {
    switch (kind) {
    case Kind::Timer: return "timer";
    case Kind::Stopwatch: return "stopwatch";
    case Kind::Recording: return "record";
    case Kind::External: return "apps";
    case Kind::Call: return "call";
    case Kind::Phone: return "phone";
    case Kind::Steam: return "gamepad";
    case Kind::Claude: return "message";
    case Kind::Antigravity:
    case Kind::ChatGPT:
    case Kind::Gemini:
    case Kind::Strata:
    case Kind::LMStudio:
    case Kind::OpenCode: return "message";
    case Kind::Transfer: return "storage-share";
    case Kind::Privacy: return "microphone";
    case Kind::Focus: return "focus";
    case Kind::Charging: return "bolt";
    case Kind::Buds: return "earbuds";
    case Kind::Quiet: return "dnd";
    case Kind::GalaxyConnect: return "devices";
    case Kind::QuickShare: return "quick-share";
    case Kind::InternetHelper: return "internet";
    case Kind::PrismOverride: return "cast";
    case Kind::Bixby: return "microphone";
    case Kind::LoginCode: return "lock";
    case Kind::Stash: return "folder";
    case Kind::Countdown: return "timer";
    }
    return "timer";
}

UINT Colour(Kind kind) {
    switch (kind) {
    case Kind::Timer: return 0x5B4BD0;
    case Kind::Stopwatch: return 0x625DE0;
    case Kind::Recording: return 0xC4121F;
    case Kind::External: return 0x536DFE;
    case Kind::Call: return 0x5865F2;
    case Kind::Phone: return 0x2EB872;
    case Kind::Steam: return 0x66C0F4;
    case Kind::Claude: return 0xD97757;
    case Kind::Antigravity: return 0x25354C;
    case Kind::ChatGPT: return 0x10A37F;
    case Kind::Gemini: return 0x4285F4;
    case Kind::Strata: return 0x408388;
    case Kind::LMStudio: return 0x8062BD;
    case Kind::OpenCode: return 0x586574;
    case Kind::Transfer: return 0x2F7FE0;
    case Kind::Privacy: return 0xE0A100;
    case Kind::Focus: return 0x1FA37A;
    case Kind::Charging: return 0x34A853;
    case Kind::Buds: return 0x3E8EDE;
    case Kind::Quiet: return 0x7A5AF8;
    case Kind::GalaxyConnect: return 0x315EFB;
    case Kind::QuickShare: return 0x2587D7;
    case Kind::InternetHelper: return 0x6757CB;
    case Kind::PrismOverride: return 0x7B61FF;
    case Kind::Bixby: return 0x4A6CF7;
    case Kind::LoginCode: return 0x3D7BFF;
    case Kind::Stash: return 0x2F7FE0;
    case Kind::Countdown: return 0xFF9F0A;
    }
    return 0x5B4BD0;
}

void Shutdown() {
    liveHost = nullptr;
    custom::StopLive();
    clock_command::Shutdown();
    commanding.clear();
    failedCommand.clear();
    clockOverride = 0;
    ResetNotifications();
    if (stop) SetEvent(stop);
    if (scanner.joinable()) scanner.join();
    if (stop) CloseHandle(stop);
    stop = nullptr;
    if (host) DestroyWindow(host);
    host = nullptr;
    watchers.clear();
    loaded = false;
    model = Model();
    found = Recording();
    clockFound = clock_app::State();
}

static void CheckClockSamples(auto& check) {
    // The Clock app's timer and stopwatch, read from a hive of the same shape.
    std::wstring clockFile = clock_app::File();
    check(!clockFile.empty(), "clockFileNamed");
    clock_app::State sample;
    sample.timer = sample.watch = true;
    sample.enabledAlarms.push_back({7,30,L""});
    sample.duration = 300ll * 10000000;
    sample.timerStart = Now() - 100ll * 10000000;
    sample.watchStart = Now() - 20ll * 10000000;
    check(clock_app::WriteSample(clockFile, sample), "sampleWritten");
    clock_app::State read;
    check(clock_app::Read(clockFile, read) && read.timer && read.timerRunning && read.watch && read.watchRunning, "runningRead");
    check(read.alarmsRead && read.enabledAlarms==sample.enabledAlarms, "onlyEnabledAlarmsRead");
    model.probing = true;
    model.clock = read;
    check(AlarmSummary()!=L"" && AlarmSummary()!=loc::Say(L"켜진 알람 없음",L"No enabled alarms",L"有効なアラームなし",L"没有启用的闹钟"), "enabledAlarmSummary");
    check(std::fabs(TimerLeft() - 200) < 2 && std::fabs(WatchElapsed() - 20) < 2, "runningTimes");
    check(List().size() >= 2, "bothListed");
    Dismiss(Kind::Timer);
    check(List().size() == 1, "dismissed");
    // Paused: what is left is kept, and the stopwatch holds.
    sample.timerStart = sample.watchStart = 0;
    sample.remaining = 120ll * 10000000;
    sample.elapsed = 45ll * 10000000;
    check(clock_app::WriteSample(clockFile, sample) && clock_app::Read(clockFile, read), "pausedWritten");
    model.clock = read;
    check(read.timer && !read.timerRunning && !read.watchRunning && std::fabs(TimerLeft() - 120) < .001 && std::fabs(WatchElapsed() - 45) < .001, "pausedTimes");
    // Reset: nothing is left over.
    sample.remaining = sample.elapsed = 0;
    check(clock_app::WriteSample(clockFile, sample) && clock_app::Read(clockFile, read) && !read.timer && !read.watch, "resetGone");
    // The watcher finds a change by itself.
    model.probing = false;
    sample.watchStart = Now();
    clock_app::WriteSample(clockFile, sample);
}

bool SelfTest(std::string& report) {
    bool all = true;
    auto check = [&](bool ok, const char* name) {
        all = all && ok;
        report += std::string(name) + (ok ? " ok; " : " FAIL; ");
    };
    auto pump = [](DWORD milliseconds) {
        ULONGLONG until = GetTickCount64() + milliseconds;
        while (GetTickCount64() < until) {
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            Sleep(10);
        }
    };
    CheckClockSamples(check);
    pump(7000);
    check(model.clock.watch && model.clock.watchRunning, "watcherReads");
    Item sampleText{Kind::Timer, true, 299.2, 300, L""};
    check(Text(sampleText) == L"05:00", "countdownText");
    sampleText = Item{Kind::Stopwatch, true, 22.54, 0, L""};
    check(Text(sampleText, true) == L"00:22.5" && Text(sampleText) == L"00:22", "stopwatchText");
    // A recording is a video held open for writing, and ends when it is let go.
    std::wstring folder = Environment(L"ONETASKBAR_RECORDINGS_FOLDER");
    if (!folder.empty()) {
        std::wstring path = folder + L"\\self-test.mp4";
        HANDLE writer = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        if (writer != INVALID_HANDLE_VALUE) WriteFile(writer, "test", 4, &written, nullptr);
        pump(1500);
        check(model.recording.active && model.recording.file == path, "recordingSeen");
        if (writer != INVALID_HANDLE_VALUE) CloseHandle(writer);
        pump(1800);
        check(!model.recording.active, "recordingEnded");
        DeleteFileW(path.c_str());
    }
    return all;
}

}  // namespace activity
}  // namespace otb
