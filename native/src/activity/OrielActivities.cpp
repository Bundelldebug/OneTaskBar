#include "activity/OrielActivities.h"
#include "gfx/Colours.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <set>

#include "core/Json.h"
#include "core/Log.h"
#include "core/RustFeatures.h"
#include "shell/Pins.h"
#include "ui/Loc.h"

namespace otb::activity::oriel {
namespace {

// A sign-in code stays this long after its notification arrived (Oriel shows its countdown in the pill).
constexpr double kCodeLife = 180;
// A finished countdown says so for this long.
constexpr double kDoneLife = 30;
constexpr wchar_t kPowerKey[] = L"oriel:power";

struct Code {
    std::wstring key, code, app;
    ULONGLONG born = 0;
    ULONGLONG copiedAt = 0;
};
std::vector<Code> codes;
std::set<std::wstring> codesSeen;
bool primed = false;  // the first notification state is what was there already: no codes are taken from it

struct Countdown {
    bool active = false, running = false, focus = false, done = false;
    double total = 0, left = 0;  // seconds; `left` while paused
    ULONGLONG endAt = 0, doneAt = 0;
} countdown;

struct PowerPlan {
    bool active = false;
    int act = 0;
    double total = 0;
    ULONGLONG endAt = 0;
} plan;

std::vector<std::wstring> stash;
bool stashLoaded = false;
UINT_PTR ticker = 0;

double Seconds(ULONGLONG from, ULONGLONG to) { return to > from ? double(to - from) / 1000 : 0; }

std::wstring StashFile() { return DataFolder() + L"\\stash.json"; }

void LoadStash() {
    if (stashLoaded) return;
    stashLoaded = true;
    const auto document = Json::ReadFile(StashFile());
    for (const auto& row : document["files"].Items()) {
        auto path = row.String();
        if (!path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) stash.push_back(path);
    }
}

void SaveStash() {
    Json files = Json::Array();
    for (const auto& path : stash) files.Push(Json::Of(path));
    Json root = Json::Object();
    root.Set("files", files);
    const std::string text = root.Serialize();
    const std::wstring path = StashFile(), temporary = path + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    const bool ok = WriteFile(file, text.data(), DWORD(text.size()), &written, nullptr) && written == text.size();
    CloseHandle(file);
    if (ok) MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    else DeleteFileW(temporary.c_str());
}

double CountdownLeft() {
    if (!countdown.active) return 0;
    if (!countdown.running) return countdown.left;
    return Seconds(GetTickCount64(), countdown.endAt);
}

std::wstring Clock(double seconds) {
    long long whole = (long long)std::ceil(std::max(0.0, seconds) - .001);
    wchar_t text[32];
    if (whole >= 3600) swprintf(text, 32, L"%lld:%02lld:%02lld", whole / 3600, whole / 60 % 60, whole % 60);
    else swprintf(text, 32, L"%lld:%02lld", whole / 60, whole % 60);
    return text;
}

bool Live() {
    if (countdown.active || countdown.done || plan.active) return true;
    return !codes.empty();
}

void Tick();

// Ticks once a second only while something counts down; nothing runs otherwise.
void Pace() {
    if (Live() && !ticker) ticker = SetTimer(nullptr, 0, 1000, [](HWND, UINT, UINT_PTR, DWORD) { Tick(); });
    else if (!Live() && ticker) {
        KillTimer(nullptr, ticker);
        ticker = 0;
    }
}

void Tick() {
    const auto now = GetTickCount64();
    codes.erase(std::remove_if(codes.begin(), codes.end(), [&](const Code& code) {
        return Seconds(code.born, now) >= kCodeLife || (code.copiedAt && Seconds(code.copiedAt, now) >= 1.6);
    }), codes.end());
    if (countdown.active && countdown.running && CountdownLeft() <= 0) {
        countdown.active = false;
        countdown.done = true;
        countdown.doneAt = now;
        MessageBeep(MB_ICONASTERISK);
    }
    if (countdown.done && Seconds(countdown.doneAt, now) >= kDoneLife) countdown.done = false;
    if (plan.active && now >= plan.endAt) {
        plan.active = false;
        // Long past its time the PC was asleep: its user is back and does not expect it any more.
        const bool late = now - plan.endAt > 60000, probe = GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) > 0;
        Log("power", late ? "plan dropped, the PC slept through it" : probe ? "plan due (isolated)" : "plan due");
        if (!late && !probe) otb_power_run(plan.act, rust::Lang());
    }
    Pace();
    NotifyChanged();
}

bool CopyText(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (memory) {
        if (void* at = GlobalLock(memory)) {
            memcpy(at, text.c_str(), bytes);
            GlobalUnlock(memory);
            ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
        }
        if (!ok) GlobalFree(memory);
    }
    CloseClipboard();
    return ok;
}

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

}  // namespace

std::wstring FindCode(const std::wstring& title, const std::wstring& body) {
    const std::wstring words = Lower(title + L"\n" + body);
    static const wchar_t* const kHints[] = {L"코드", L"인증", L"otp", L"code", L"verification", L"passcode", L"one-time", L"보안 번호",
                                            L"확인 번호", L"認証", L"確認コード", L"验证码", L"驗證碼", L"pin"};
    if (std::none_of(std::begin(kHints), std::end(kHints), [&](const wchar_t* hint) { return words.find(hint) != std::wstring::npos; }))
        return L"";
    // 4-8 digits, or two groups of three ("482 913", "482-913"), not part of a phone number, a date, a time or an amount.
    auto digit = [&](size_t at) { return at < words.size() && std::iswdigit(words[at]); };
    for (size_t i = 0; i < words.size(); ++i) {
        if (!digit(i) || (i > 0 && digit(i - 1))) continue;
        size_t end = i;
        while (digit(end)) ++end;
        std::wstring code = words.substr(i, end - i);
        if (code.size() == 3 && end + 3 < words.size() + 1 && (words[end] == L' ' || words[end] == L'-') && digit(end + 1) && digit(end + 2) &&
            digit(end + 3) && !digit(end + 4)) {
            code += words.substr(end + 1, 3);
            end += 4;
        }
        const wchar_t before = i > 0 ? words[i - 1] : 0, after = end < words.size() ? words[end] : 0;
        const bool joined = (before == L'-' && i > 1 && digit(i - 2)) || (after == L'-' && digit(end + 1));
        const bool marked = before == L'+' || before == L':' || before == L'/' || before == L'.' || before == L',' || before == L'$' ||
                            before == L'₩' || after == L':' || after == L'/' || ((after == L'.' || after == L',') && digit(end + 1)) ||
                            after == L'%' || after == L'원';
        const bool year = code.size() == 4 && (code.rfind(L"19", 0) == 0 || code.rfind(L"20", 0) == 0);
        if (code.size() >= 4 && code.size() <= 8 && !joined && !marked && !year) return code;
        i = end;
    }
    return L"";
}

bool OwnsCode(const std::wstring& appId,UINT32 id) {
    const auto key=L"code:"+appId+L":"+std::to_wstring(id);
    return std::any_of(codes.begin(),codes.end(),[&](const Code& c){return c.key==key;});
}
void ObserveCodes(const NotificationFeed::State& state) {
    if (state.access != NotificationFeed::Access::Allowed) return;
    const auto settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    const bool wanted = settings["LiveLoginCodes"].Bool(true);
    bool changed = false;
    FILETIME utc{};
    GetSystemTimeAsFileTime(&utc);
    const INT64 now = (INT64(utc.dwHighDateTime) << 32) | utc.dwLowDateTime;
    for (const auto& notification : state.items) {
        const std::wstring key = L"code:" + notification.appId + L":" + std::to_wstring(notification.id);
        if (!codesSeen.insert(key).second || !primed || !wanted) continue;
        const double age = double(now - notification.created) / 1e7;
        if (notification.created <= 0 || age < -5 || age > kCodeLife) continue;
        const auto code = FindCode(notification.title, notification.body);
        if (code.empty()) continue;
        Code row;
        row.key = key;
        row.code = code;
        row.app = notification.app;
        row.born = GetTickCount64() - ULONGLONG(std::max(0.0, age) * 1000);
        codes.push_back(row);
        changed = true;
        Log("oriel", "sign-in code from a notification");
    }
    primed = true;
    if (codesSeen.size() > 4096) codesSeen.clear();
    if (changed) {
        Pace();
        NotifyChanged();
    }
}

bool CurrentCountdown(Item& item) {
    if (!countdown.active && !countdown.done) return false;
    item = Item{};
    item.kind = Kind::Countdown;
    item.running = countdown.active && countdown.running;
    item.key = L"oriel:countdown";
    item.title = countdown.focus ? L"집중" : L"타이머";
    item.seconds = CountdownLeft();
    item.total = countdown.total;
    item.detail = countdown.done ? L"완료" : Clock(item.seconds);
    item.progress = countdown.done ? 1 : 1 - item.seconds / std::max(1.0, countdown.total);
    item.label = countdown.focus ? L"focus" : L"timer";
    item.accent = countdown.focus ? colour::kFocusActivity : Colour(Kind::Countdown);
    return true;
}

std::vector<Item> Items() {
    LoadStash();
    std::vector<Item> items;
    const auto now = GetTickCount64();
    for (const auto& code : codes) {
        Item item;
        item.kind = Kind::LoginCode;
        item.running = !code.copiedAt;
        item.key = code.key;
        std::wstring shown = code.code;
        if (shown.size() == 6) shown = shown.substr(0, 3) + L" " + shown.substr(3);
        item.title = shown;
        item.detail = code.copiedAt ? L"복사됨" : code.app;
        item.label = code.code;
        item.seconds = std::max(0.0, kCodeLife - Seconds(code.born, now));
        item.total = kCodeLife;
        item.progress = 1 - item.seconds / kCodeLife;
        item.accent = Colour(Kind::LoginCode);
        items.push_back(std::move(item));
    }
    if (!stash.empty()) {
        Item item;
        item.kind = Kind::Stash;
        item.running = false;
        item.key = L"oriel:stash";
        item.title = L"보관함";
        item.detail = loc::Fill(L"파일 {}개", {std::to_wstring(stash.size())});
        item.accent = Colour(Kind::Stash);
        items.push_back(std::move(item));
    }
    Item timer;
    if (CurrentCountdown(timer)) items.push_back(std::move(timer));
    if (plan.active) {
        Item item;
        item.kind = Kind::Countdown;
        item.running = true;
        item.key = kPowerKey;
        item.title = rust::Take(otb_power_title(plan.act, rust::Lang()));
        item.seconds = PowerLeft();
        item.total = plan.total;
        item.detail = Clock(item.seconds);
        item.progress = 1 - item.seconds / std::max(1.0, plan.total);
        item.label = L"power";
        item.symbol = plan.act == 5 ? "pause" : "power";
        item.accent = colour::kFailedActivity;
        items.push_back(std::move(item));
    }
    return items;
}

bool Open(const Item& item) {
    if (item.kind == Kind::LoginCode) {
        for (auto& code : codes) {
            if (code.key != item.key) continue;
            if (CopyText(code.code)) code.copiedAt = GetTickCount64();
            Pace();
            NotifyChanged();
        }
        return true;
    }
    if (item.kind == Kind::Stash) {
        if (openStash) openStash();
        return true;
    }
    if (item.key == kPowerKey) return true;  // only called off, never paused
    if (item.kind == Kind::Countdown) {
        if (countdown.done) {
            countdown.done = false;
        } else if (countdown.running) {
            countdown.left = CountdownLeft();
            countdown.running = false;
        } else if (countdown.active) {
            countdown.endAt = GetTickCount64() + ULONGLONG(countdown.left * 1000);
            countdown.running = true;
        }
        Pace();
        NotifyChanged();
        return true;
    }
    return false;
}

bool Dismiss(const Item& item) {
    if (item.kind == Kind::LoginCode) {
        codes.erase(std::remove_if(codes.begin(), codes.end(), [&](const Code& code) { return code.key == item.key; }), codes.end());
    } else if (item.kind == Kind::Stash) {
        StashClear();
        return true;
    } else if (item.key == kPowerKey) {
        CancelPower();
        return true;
    } else if (item.kind == Kind::Countdown) {
        StopCountdown();
        return true;
    } else {
        return false;
    }
    Pace();
    NotifyChanged();
    return true;
}

std::vector<std::wstring> Stash() {
    LoadStash();
    return stash;
}

void StashAdd(const std::vector<std::wstring>& paths) {
    LoadStash();
    bool changed = false;
    for (const auto& path : paths) {
        if (path.empty()) continue;
        auto same = std::find_if(stash.begin(), stash.end(), [&](const std::wstring& kept) { return _wcsicmp(kept.c_str(), path.c_str()) == 0; });
        if (same != stash.end()) stash.erase(same);
        stash.push_back(path);
        changed = true;
    }
    while (stash.size() > 64) stash.erase(stash.begin());
    if (!changed) return;
    SaveStash();
    NotifyChanged();
}

void StashRemove(const std::wstring& path) {
    LoadStash();
    auto same = std::find_if(stash.begin(), stash.end(), [&](const std::wstring& kept) { return _wcsicmp(kept.c_str(), path.c_str()) == 0; });
    if (same == stash.end()) return;
    stash.erase(same);
    SaveStash();
    NotifyChanged();
}

void StashClear() {
    LoadStash();
    if (stash.empty()) return;
    stash.clear();
    SaveStash();
    NotifyChanged();
}

void StartCountdown(double seconds, bool focus) {
    countdown = Countdown{};
    countdown.active = countdown.running = true;
    countdown.focus = focus;
    countdown.total = countdown.left = std::clamp(seconds, 1.0, 24.0 * 3600);
    countdown.endAt = GetTickCount64() + ULONGLONG(countdown.total * 1000);
    Pace();
    NotifyChanged();
}

void StopCountdown() {
    if (!countdown.active && !countdown.done) return;
    countdown = Countdown{};
    Pace();
    NotifyChanged();
}

void PlanPower(double seconds, int act) {
    plan = PowerPlan{true, act, std::clamp(seconds, 1.0, 24.0 * 3600), 0};
    plan.endAt = GetTickCount64() + ULONGLONG(plan.total * 1000);
    Log("power", "planned act " + std::to_string(act) + " in " + std::to_string(int(plan.total)) + " s");
    Pace();
    NotifyChanged();
}

void CancelPower() {
    if (!plan.active) {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) otb_power_cancel();
        return;
    }
    plan = {};
    Log("power", "plan called off");
    Pace();
    NotifyChanged();
}

double PowerLeft() { return plan.active ? Seconds(GetTickCount64(), plan.endAt) : 0; }

void Probe(bool show) {
    codes.clear();
    if (show) {
        Code code;
        code.key = L"code:probe";
        code.code = L"482913";
        code.app = L"메시지";
        code.born = GetTickCount64() - 40000;
        codes.push_back(code);
        StartCountdown(600, false);
        countdown.endAt -= 150000;
    } else {
        StopCountdown();
    }
    Pace();
    NotifyChanged();
}

void ProbeCopied() {
    for (auto& code : codes) code.copiedAt = GetTickCount64();
    Pace();
    NotifyChanged();
}

bool SelfTest(std::string& report) {
    struct Case {
        const wchar_t* title;
        const wchar_t* body;
        const wchar_t* code;
    };
    const Case cases[] = {
        {L"메시지", L"[Web발신] 인증번호 [482913]을 입력해주세요", L"482913"},
        {L"Sam", L"Your verification code is 482 913", L"482913"},
        {L"GitHub", L"Your one-time code: 70214 expires in 10 minutes", L"70214"},
        {L"Sam", L"Still on for seven? I booked the table for 2026", L""},
        {L"Bank", L"Code 2026 is not a code", L""},
        {L"메시지", L"010-1234-5678 로 연락 주세요 코드", L""},
        {L"Google", L"G-123456 is your Google verification code", L"123456"},
    };
    bool ok = true;
    for (const auto& item : cases) {
        const auto found = FindCode(item.title, item.body);
        const bool pass = found == item.code;
        ok = ok && pass;
        report += std::string(pass ? "1" : "0");
    }
    return ok;
}

}  // namespace otb::activity::oriel
