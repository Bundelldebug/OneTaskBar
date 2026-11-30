#include "activity/Activities.h"

#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <thread>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"

namespace otb {
namespace activity {
namespace {

constexpr UINT kRecordingMessage = WM_APP + 1;
constexpr UINT_PTR kDone = 1;

// UTC, in 100 ns units, so a running timer survives a restart.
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
    bool timer = false, timerRunning = false;
    int total = 0;
    double left = 0;     // when paused; while running, what was left at `since`
    long long since = 0;
    bool watch = false, watchRunning = false;
    double elapsed = 0;  // before `watchSince`
    long long watchSince = 0;
    Recording recording;
};

Model model;
std::vector<HWND> watchers;
std::function<void(int)> done;
HWND host = nullptr;
bool loaded = false;

std::thread scanner;
HANDLE stop = nullptr;
std::mutex gate;
Recording found;  // the scanner's answer, under `gate`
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

// Beside the app's other state; a test's data folder takes it along.
std::wstring StateFile() {
    return (Environment(L"ONETASKBAR_DATA_FOLDER").empty() ? DataFolder() : LegacyDataFolder()) + L"\\activities.json";
}

void Save() {
    Json root = Json::Object();
    if (model.timer) {
        Json timer = Json::Object();
        timer.Set("total", Json::Of(double(model.total)));
        timer.Set("left", Json::Of(model.left));
        timer.Set("since", Json::Of(model.timerRunning ? std::to_wstring(model.since) : std::wstring()));
        root.Set("timer", timer);
    }
    if (model.watch) {
        Json watch = Json::Object();
        watch.Set("elapsed", Json::Of(model.elapsed));
        watch.Set("since", Json::Of(model.watchRunning ? std::to_wstring(model.watchSince) : std::wstring()));
        root.Set("stopwatch", watch);
    }
    std::string text = root.Serialize();
    std::wstring path = StateFile(), temporary = path + L".tmp";
    FILE* file = _wfopen(temporary.c_str(), L"wb");
    if (!file) return;
    bool written = fwrite(text.data(), 1, text.size(), file) == text.size();
    fclose(file);
    if (written) MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

double TimerLeft() { return model.timerRunning ? model.left - Since(model.since) : model.left; }
double WatchElapsed() { return model.elapsed + (model.watchRunning ? Since(model.watchSince) : 0); }

void Tell() {
    for (HWND window : watchers) PostMessageW(window, kChangedMessage, 0, 0);
}

void Arm() {
    if (!host) return;
    KillTimer(host, kDone);
    if (!model.timer || !model.timerRunning) return;
    // At most a minute at a time: the clock may be changed and the PC may sleep.
    double left = std::clamp(TimerLeft(), 0.0, 60.0);
    SetTimer(host, kDone, UINT(left * 1000) + 15, nullptr);
}

void Changed() {
    Save();
    Arm();
    Tell();
}

void Expire() {
    if (!model.timer || !model.timerRunning) return;
    if (TimerLeft() > .05) {
        Arm();
        return;
    }
    int total = model.total;
    model.timer = false;
    Changed();
    Log("activity", "timer done " + std::to_string(total));
    if (done) done(total);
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

void Watching(HWND target) {
    std::vector<Folder> folders = Folders();
    std::vector<HANDLE> handles{stop};
    for (const auto& folder : folders) {
        HANDLE change = FindFirstChangeNotificationW(folder.path.c_str(), folder.subtree,
                                                     FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (change != INVALID_HANDLE_VALUE) handles.push_back(change);
    }
    Log("activity", "watching " + std::to_string(handles.size() - 1) + " of " + std::to_string(folders.size()) + " recording folders");
    Recording last;
    ULONGLONG scanned = 0;
    while (true) {
        // Idle until a folder changes; while a recording runs, look once a second whether its file was let go.
        DWORD result = WaitForMultipleObjects(DWORD(handles.size()), handles.data(), FALSE, last.active ? 1000 : INFINITE);
        if (result == WAIT_OBJECT_0 || result == WAIT_FAILED) break;
        if (result > WAIT_OBJECT_0 && result < WAIT_OBJECT_0 + handles.size()) {
            FindNextChangeNotification(handles[result - WAIT_OBJECT_0]);
            // A recorder writes several times a second: at most two looks a second.
            ULONGLONG since = GetTickCount64() - scanned;
            if (since < 500 && WaitForSingleObject(stop, DWORD(500 - since)) == WAIT_OBJECT_0) break;
        }
        Recording next = Scan(folders);
        scanned = GetTickCount64();
        if (next.active == last.active && next.file == last.file) continue;
        last = next;
        {
            std::lock_guard<std::mutex> lock(gate);
            found = next;
        }
        PostMessageW(target, kRecordingMessage, 0, 0);
    }
    for (size_t i = 1; i < handles.size(); ++i) FindCloseChangeNotification(handles[i]);
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_TIMER && w == kDone) {
        Expire();
        return 0;
    }
    if (message == kRecordingMessage) {
        {
            std::lock_guard<std::mutex> lock(gate);
            model.recording = found;
        }
        Log("activity", model.recording.active ? "recording " + Narrow(model.recording.file) : "recording ended");
        Tell();
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

void Start() {
    if (loaded) return;
    loaded = true;
    Json root = Json::ReadFile(StateFile());
    const Json& timer = root["timer"];
    if (!timer.IsNull()) {
        model.timer = true;
        model.total = int(timer["total"].Number(0));
        model.left = timer["left"].Number(0);
        model.since = _wtoi64(timer["since"].String().c_str());
        model.timerRunning = model.since > 0;
        // One that ran out while the app was away is simply gone.
        if (model.total <= 0 || TimerLeft() <= 0) model.timer = model.timerRunning = false;
    }
    const Json& watch = root["stopwatch"];
    if (!watch.IsNull()) {
        model.watch = true;
        model.elapsed = watch["elapsed"].Number(0);
        model.watchSince = _wtoi64(watch["since"].String().c_str());
        model.watchRunning = model.watchSince > 0;
    }
    WNDCLASSW type{};
    type.lpfnWndProc = Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.Activities";
    RegisterClassW(&type);
    host = CreateWindowExW(0, type.lpszClassName, L"One TaskBar · activities", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    Arm();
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
    if (model.recording.active) items.push_back(Item{Kind::Recording, true, std::max(0.0, Since(model.recording.started)), 0, model.recording.file});
    if (model.timer) items.push_back(Item{Kind::Timer, model.timerRunning, std::max(0.0, TimerLeft()), double(model.total), L""});
    if (model.watch) items.push_back(Item{Kind::Stopwatch, model.watchRunning, std::max(0.0, WatchElapsed()), 0, L""});
    return items;
}

bool Any() { return !List().empty(); }

void StartTimer(int seconds) {
    Start();
    model.timer = model.timerRunning = true;
    model.total = std::clamp(seconds, 1, 24 * 3600 - 1);
    model.left = model.total;
    model.since = Now();
    Changed();
}

void AddTime(int seconds) {
    if (!model.timer) return;
    double left = std::clamp(TimerLeft() + seconds, 1.0, double(24 * 3600 - 1));
    model.total = std::max(model.total + seconds, int(std::ceil(left)));
    model.left = left;
    if (model.timerRunning) model.since = Now();
    Changed();
}

void StartStopwatch() {
    Start();
    model.watch = model.watchRunning = true;
    model.elapsed = 0;
    model.watchSince = Now();
    Changed();
}

void TogglePause(Kind kind) {
    if (kind == Kind::Timer && model.timer) {
        if (model.timerRunning) model.left = std::max(0.0, TimerLeft());
        else model.since = Now();
        model.timerRunning = !model.timerRunning;
        Changed();
    } else if (kind == Kind::Stopwatch && model.watch) {
        if (model.watchRunning) model.elapsed = WatchElapsed();
        else model.watchSince = Now();
        model.watchRunning = !model.watchRunning;
        Changed();
    }
}

void Reset(Kind kind) {
    if (kind == Kind::Timer && model.timer) {
        model.timerRunning = false;
        model.left = model.total;
        Changed();
    } else if (kind == Kind::Stopwatch && model.watch) {
        model.watchRunning = false;
        model.elapsed = 0;
        Changed();
    }
}

void Close(Kind kind) {
    if (kind == Kind::Timer) model.timer = model.timerRunning = false;
    else if (kind == Kind::Stopwatch) model.watch = model.watchRunning = false;
    else return;
    Changed();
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
            if (!IsWindowVisible(window) || GetWindowTextLengthW(window) == 0 ||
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

void OnTimerDone(std::function<void(int)> handler) { done = std::move(handler); }

std::wstring Text(const Item& item, bool tenths) {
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

std::wstring Title(Kind kind) { return kind == Kind::Timer ? L"타이머" : kind == Kind::Stopwatch ? L"스톱워치" : L"화면 녹화"; }

const char* Glyph(Kind kind) { return kind == Kind::Timer ? "timer" : kind == Kind::Stopwatch ? "stopwatch" : "record"; }

UINT Colour(Kind kind) { return kind == Kind::Timer ? 0x5B4BD0 : kind == Kind::Stopwatch ? 0xF08A24 : 0xC4121F; }

void Shutdown() {
    if (stop) SetEvent(stop);
    if (scanner.joinable()) scanner.join();
    if (stop) CloseHandle(stop);
    stop = nullptr;
    if (host) DestroyWindow(host);
    host = nullptr;
    watchers.clear();
    done = nullptr;
    loaded = false;
    model = Model();
    found = Recording();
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
    int finished = 0;
    OnTimerDone([&](int total) { finished = total; });
    Close(Kind::Timer);
    Close(Kind::Stopwatch);
    StartTimer(1);
    StartStopwatch();
    check(List().size() >= 2, "bothListed");
    pump(300);
    TogglePause(Kind::Stopwatch);
    double held = WatchElapsed();
    pump(200);
    check(std::fabs(WatchElapsed() - held) < .001 && held > .25 && held < 1, "pauseHolds");
    // Saved and read back.
    Json saved = Json::ReadFile(StateFile());
    check(!saved["stopwatch"].IsNull() && !saved["timer"].IsNull(), "saved");
    pump(900);
    check(finished == 1 && !model.timer, "timerRunsOut");
    Reset(Kind::Stopwatch);
    check(WatchElapsed() == 0, "reset");
    Close(Kind::Stopwatch);
    Item sample{Kind::Timer, true, 299.2, 300, L""};
    check(Text(sample) == L"05:00", "countdownText");
    sample = Item{Kind::Stopwatch, true, 22.54, 0, L""};
    check(Text(sample, true) == L"00:22.5" && Text(sample) == L"00:22", "stopwatchText");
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
    OnTimerDone(nullptr);
    return all;
}

}  // namespace activity
}  // namespace otb
