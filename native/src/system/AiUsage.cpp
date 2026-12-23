#include "system/AiUsage.h"

#include <windows.h>
#include <appmodel.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/Background.h"
#include "core/RustCore.h"
#include "ui/Loc.h"
#include "ui/MediaCard.h"

namespace otb::ai_usage {
namespace {

std::mutex gate;
std::vector<Entry> cached;
ULONGLONG lastRefresh = 0;
std::atomic<bool> refreshing{false};
bool probeActive = false;
std::vector<Entry> probeEntries;

std::wstring EnvPath(const wchar_t* name) {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetEnvironmentVariableW(name, buf, ARRAYSIZE(buf));
    return (n > 0 && n < ARRAYSIZE(buf)) ? std::wstring(buf, n) : std::wstring();
}

bool PathExists(const std::wstring& path) {
    return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool HasPackageFamily(const wchar_t* family) {
    UINT32 count = 0, len = 0;
    LONG rc = GetPackagesByPackageFamily(family, &count, nullptr, &len, nullptr);
    return rc == ERROR_INSUFFICIENT_BUFFER && count > 0;
}

bool HasAppsFolderItem(const wchar_t* appId) {
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (FAILED(SHParseDisplayName((std::wstring(L"shell:AppsFolder\\") + appId).c_str(), nullptr, &pidl, 0, nullptr)) || !pidl)
        return false;
    CoTaskMemFree(pidl);
    return true;
}

std::wstring FormatTokens(long long tokens) {
    wchar_t buf[32]{};
    if (tokens >= 1000000) swprintf(buf, 32, L"%.1fM tok", double(tokens) / 1000000.0);
    else if (tokens >= 1000) swprintf(buf, 32, L"%.0fK tok", double(tokens) / 1000.0);
    else swprintf(buf, 32, L"%lld tok", tokens);
    return buf;
}

std::wstring FormatResetUnix(long long epochSeconds, bool withDate = false) {
    if (epochSeconds <= 0) return {};
    ULARGE_INTEGER li{};
    li.QuadPart = (unsigned long long)(epochSeconds + 11644473600LL) * 10000000ULL;
    FILETIME ft{li.LowPart, li.HighPart}, local{};
    SYSTEMTIME st{};
    if (!FileTimeToLocalFileTime(&ft, &local) || !FileTimeToSystemTime(&local, &st)) return {};
    wchar_t buf[32]{};
    if (withDate) swprintf(buf, 32, L"%02d/%02d %02d:%02d", st.wMonth, st.wDay, st.wHour, st.wMinute);
    else swprintf(buf, 32, L"%02d:%02d", st.wHour, st.wMinute);
    return std::wstring(loc::Say(L"초기화 ", L"Resets ", L"リセット ", L"重置 ")) + buf;
}

struct RecentFile {
    std::wstring path;
    ULONGLONG writeTicks = 0;
};

void CollectRecentFiles(const std::wstring& root, const wchar_t* ext, ULONGLONG minTicks, int maxDepth, std::vector<RecentFile>& out) {
    if (maxDepth < 0 || !PathExists(root)) return;
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileExW((root + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        std::wstring full = root + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (maxDepth > 0) CollectRecentFiles(full, ext, minTicks, maxDepth - 1, out);
        } else {
            ULONGLONG ticks = (ULONGLONG(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
            if (ticks < minTicks) continue;
            size_t extLen = wcslen(ext);
            size_t nameLen = wcslen(fd.cFileName);
            if (extLen == 0 || (nameLen >= extLen && _wcsicmp(fd.cFileName + nameLen - extLen, ext) == 0)) {
                out.push_back({std::move(full), ticks});
            }
        }
    } while (out.size() < 256 && FindNextFileW(find, &fd));
    FindClose(find);
}

std::string ReadTail(const std::wstring& path, size_t maxBytes) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    if (!in) return {};
    auto sz = in.tellg();
    if (sz <= 0) return {};
    size_t readLen = std::min<size_t>(size_t(sz), maxBytes);
    in.seekg(sz - std::streamoff(readLen));
    std::string buf(readLen, '\0');
    in.read(buf.data(), std::streamsize(readLen));
    return buf;
}

// What the newest session logs say of the two windows: an exact share where Codex wrote one, else tokens and sessions.
struct CodexTotals {
    int exact5h, exact7d;
    long long reset5h, reset7d, tokens5h, tokens7d;
    int sessions5h, sessions7d;
};

static CodexTotals ReadCodexTotals(const std::vector<RecentFile>& files, ULONGLONG cut5h) {
    int exact5h = -1, exact7d = -1;
    long long reset5h = 0, reset7d = 0;
    long long tokens5h = 0, tokens7d = 0;
    int sessions5h = 0, sessions7d = int(files.size());
    for (size_t i = 0; i < files.size() && i < 20; ++i) {
        const bool in5h = files[i].writeTicks >= cut5h;
        if (in5h) ++sessions5h;
        std::string tail = ReadTail(files[i].path, 65536);
        if (tail.empty()) continue;
        OtbCodexScan scan{};
        otb_ai_scan_codex_tail(reinterpret_cast<const uint8_t*>(tail.data()), tail.size(),
                               exact5h < 0 ? 1 : 0, exact7d < 0 ? 1 : 0, &scan);
        if (exact5h < 0 && scan.exact_5h >= 0) {
            exact5h = scan.exact_5h;
            reset5h = scan.reset_5h;
        }
        if (exact7d < 0 && scan.exact_7d >= 0) {
            exact7d = scan.exact_7d;
            reset7d = scan.reset_7d;
        }
        if (scan.total_tokens > 0) {
            tokens7d += scan.total_tokens;
            if (in5h) tokens5h += scan.total_tokens;
        }
    }
    return {exact5h, exact7d, reset5h, reset7d, tokens5h, tokens7d, sessions5h, sessions7d};
}

static void FillFiveHours(Entry& e, const CodexTotals& codex) {
    if (codex.exact5h >= 0) {
        e.usedPercent = codex.exact5h;
        e.exactLimit = true;
        e.summary = std::to_wstring(codex.exact5h) + L"%";
        std::wstring rst = FormatResetUnix(codex.reset5h, false);
        e.detail = L"5h · " + (!rst.empty() ? rst : (codex.tokens5h > 0 ? FormatTokens(codex.tokens5h) : std::wstring(loc::T(L"한도"))));
    } else {
        int est = codex.tokens5h > 0 ? int(std::min<long long>(100, codex.tokens5h / 15000)) : std::min(100, codex.sessions5h * 12);
        e.usedPercent = std::clamp(est, 0, 100);
        e.summary = std::to_wstring(e.usedPercent) + L"%";
        e.detail = codex.tokens5h > 0 ? (L"5h · " + FormatTokens(codex.tokens5h))
                 : codex.sessions5h > 0 ? (std::wstring(loc::T(L"5h · 세션 ")) + std::to_wstring(codex.sessions5h))
                 : std::wstring(loc::T(L"5h · 대기 중"));
    }
}

static void FillWeek(Entry& e, const CodexTotals& codex) {
    if (codex.exact7d >= 0) {
        e.weeklyPercent = codex.exact7d;
        e.exactWeekly = true;
        e.weeklySummary = std::to_wstring(codex.exact7d) + L"%";
        std::wstring rst = FormatResetUnix(codex.reset7d, true);
        e.weeklyDetail = std::wstring(loc::T(L"주간 · ")) + (!rst.empty() ? rst : (codex.tokens7d > 0 ? FormatTokens(codex.tokens7d) : std::wstring(loc::T(L"한도"))));
    } else {
        int estW = codex.tokens7d > 0 ? int(std::min<long long>(100, codex.tokens7d / 150000)) : std::min(100, codex.sessions7d * 4);
        e.weeklyPercent = std::clamp(estW, 0, 100);
        e.weeklySummary = std::to_wstring(e.weeklyPercent) + L"%";
        e.weeklyDetail = codex.tokens7d > 0 ? (std::wstring(loc::T(L"주간 · ")) + FormatTokens(codex.tokens7d))
                       : codex.sessions7d > 0 ? (std::wstring(loc::T(L"주간 · 세션 ")) + std::to_wstring(codex.sessions7d))
                       : std::wstring(loc::T(L"주간 · 대기 중"));
    }
}

Entry ScanChatGPT(const std::wstring& profile, const std::wstring& localApp, ULONGLONG nowTicks) {
    Entry e;
    e.service = Service::ChatGPT;
    e.name = L"ChatGPT";
    e.color = 0x10A37F;
    const bool hasChatGptPkg = HasPackageFamily(L"OpenAI.ChatGPT-Desktop_2p2nqsd0c76g0");
    const bool hasCodexPkg = HasPackageFamily(L"OpenAI.Codex_2p2nqsd0c76g0");
    const std::wstring codexDir = profile + L"\\.codex";
    const std::wstring openaiDir = localApp + L"\\OpenAI";
    const std::wstring chatgptExe = localApp + L"\\Programs\\ChatGPT\\ChatGPT.exe";
    e.installed = hasChatGptPkg || hasCodexPkg || PathExists(codexDir) || PathExists(openaiDir) || PathExists(chatgptExe);
    if (!e.installed) return e;
    if (hasChatGptPkg) e.launchAppId = L"OpenAI.ChatGPT-Desktop_2p2nqsd0c76g0!App";
    else if (hasCodexPkg) e.launchAppId = L"OpenAI.Codex_2p2nqsd0c76g0!App";
    else if (PathExists(chatgptExe)) e.launchExe = chatgptExe;

    // Inspect recent user-owned Codex session rollout JSONL logs for exact rate_limits or 5h token activity.
    const ULONGLONG cut5h = nowTicks > 5ULL * 3600ULL * 10000000ULL ? nowTicks - 5ULL * 3600ULL * 10000000ULL : 0;
    const ULONGLONG cut7d = nowTicks > 7ULL * 86400ULL * 10000000ULL ? nowTicks - 7ULL * 86400ULL * 10000000ULL : 0;
    std::vector<RecentFile> files;
    CollectRecentFiles(codexDir + L"\\sessions", L".jsonl", cut7d, 4, files);
    std::sort(files.begin(), files.end(), [](const RecentFile& a, const RecentFile& b) { return a.writeTicks > b.writeTicks; });

    const CodexTotals codex = ReadCodexTotals(files, cut5h);
    FillFiveHours(e, codex);
    FillWeek(e, codex);
    return e;
}

struct ClaudeTotals {
    long long tokens5h, tokens7d;
    int turns5h, turns7d;
};

static ClaudeTotals ReadClaudeTotals(const std::vector<RecentFile>& files, ULONGLONG cut5h) {
    long long tokens5h = 0, tokens7d = 0;
    int turns5h = 0, turns7d = 0;
    for (size_t i = 0; i < files.size() && i < 32; ++i) {
        const bool in5h = files[i].writeTicks >= cut5h;
        std::string chunk = ReadTail(files[i].path, 131072);
        if (chunk.empty()) continue;
        OtbClaudeScan scan{};
        otb_ai_scan_claude_chunk(reinterpret_cast<const uint8_t*>(chunk.data()), chunk.size(), &scan);
        if (scan.turns > 0) {
            tokens7d += scan.tokens;
            turns7d += scan.turns;
            if (in5h) {
                tokens5h += scan.tokens;
                turns5h += scan.turns;
            }
        }
    }
    return {tokens5h, tokens7d, turns5h, turns7d};
}

Entry ScanClaude(const std::wstring& profile, const std::wstring& localApp, const std::wstring& appData, ULONGLONG nowTicks) {
    Entry e;
    e.service = Service::Claude;
    e.name = L"Claude";
    e.color = 0xD97757;
    const bool hasPkg = HasPackageFamily(L"Claude_pzs8sxrjxfjjc");
    const std::wstring claudeHome = profile + L"\\.claude";
    const std::wstring claudeLocal = localApp + L"\\AnthropicClaude";
    const std::wstring claudeRoam = appData + L"\\Claude";
    e.installed = hasPkg || PathExists(claudeHome) || PathExists(claudeLocal) || PathExists(claudeRoam);
    if (!e.installed) return e;
    if (hasPkg) e.launchAppId = L"Claude_pzs8sxrjxfjjc!Claude";
    else if (PathExists(claudeLocal + L"\\claude.exe")) e.launchExe = claudeLocal + L"\\claude.exe";

    const ULONGLONG cut5h = nowTicks > 5ULL * 3600ULL * 10000000ULL ? nowTicks - 5ULL * 3600ULL * 10000000ULL : 0;
    const ULONGLONG cut7d = nowTicks > 7ULL * 86400ULL * 10000000ULL ? nowTicks - 7ULL * 86400ULL * 10000000ULL : 0;
    std::vector<RecentFile> files;
    CollectRecentFiles(claudeHome + L"\\projects", L".jsonl", cut7d, 3, files);
    std::sort(files.begin(), files.end(), [](const RecentFile& a, const RecentFile& b) { return a.writeTicks > b.writeTicks; });

    const auto [tokens5h, tokens7d, turns5h, turns7d] = ReadClaudeTotals(files, cut5h);
    // Claude Pro/Max uses a rolling 5-hour window (~45 turns / ~400K tokens) and a 7-day weekly window (~450 turns / ~4M tokens).
    e.usedPercent = std::clamp(std::max(turns5h * 100 / 45, int(tokens5h / 4000)), 0, 100);
    e.summary = std::to_wstring(e.usedPercent) + L"%";
    e.detail = turns5h > 0 ? (L"5h · " + std::to_wstring(turns5h) + loc::T(L"회 · ") + FormatTokens(tokens5h))
                           : std::wstring(loc::T(L"5h · 사용 없음"));
    e.weeklyPercent = std::clamp(std::max(turns7d * 100 / 450, int(tokens7d / 40000)), 0, 100);
    e.weeklySummary = std::to_wstring(e.weeklyPercent) + L"%";
    e.weeklyDetail = turns7d > 0 ? (std::wstring(loc::T(L"주간 · ")) + std::to_wstring(turns7d) + loc::T(L"회 · ") + FormatTokens(tokens7d))
                                 : std::wstring(loc::T(L"주간 · 사용 없음"));
    return e;
}

Entry ScanAntigravity(const std::wstring& profile, const std::wstring& localApp, ULONGLONG nowTicks) {
    Entry e;
    e.service = Service::Antigravity;
    e.name = L"Antigravity · Gemini";
    e.color = 0x4285F4;
    const std::wstring agyDir = profile + L"\\.gemini\\antigravity";
    const std::wstring agyExe = localApp + L"\\Programs\\Antigravity\\Antigravity.exe";
    e.installed = PathExists(agyDir) || PathExists(agyExe) || HasAppsFolderItem(L"Electron.App.Antigravity");
    if (!e.installed) return e;
    if (PathExists(agyExe)) e.launchExe = agyExe;
    else e.launchAppId = L"Electron.App.Antigravity";

    const ULONGLONG cut5h = nowTicks > 5ULL * 3600ULL * 10000000ULL ? nowTicks - 5ULL * 3600ULL * 10000000ULL : 0;
    const ULONGLONG cut7d = nowTicks > 7ULL * 86400ULL * 10000000ULL ? nowTicks - 7ULL * 86400ULL * 10000000ULL : 0;
    std::vector<RecentFile> convs;
    CollectRecentFiles(agyDir + L"\\conversations", L"", cut7d, 1, convs);
    long long bytes5h = 0, bytes7d = 0;
    int convs5h = 0, convs7d = 0;
    for (const auto& f : convs) {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        long long sz = 0;
        if (GetFileAttributesExW(f.path.c_str(), GetFileExInfoStandard, &d))
            sz = (static_cast<long long>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
        ++convs7d;
        bytes7d += sz;
        if (f.writeTicks >= cut5h) {
            ++convs5h;
            bytes5h += sz;
        }
    }
    e.usedPercent = std::clamp(std::max(convs5h * 14, int(bytes5h / 450000LL)), 0, 100);
    e.summary = std::to_wstring(e.usedPercent) + L"%";
    e.detail = convs5h > 0 ? (L"Gemini 5h · " + std::wstring(loc::T(L"대화 ")) + std::to_wstring(convs5h) + loc::T(L"개"))
                           : std::wstring(loc::T(L"Gemini 5h · 사용 없음"));
    e.weeklyPercent = std::clamp(std::max(convs7d * 3, int(bytes7d / 3600000LL)), 0, 100);
    e.weeklySummary = std::to_wstring(e.weeklyPercent) + L"%";
    e.weeklyDetail = convs7d > 0 ? (L"Gemini " + std::wstring(loc::T(L"주간 · 대화 ")) + std::to_wstring(convs7d) + loc::T(L"개"))
                                 : std::wstring(loc::T(L"Gemini 주간 · 사용 없음"));
    return e;
}

std::vector<Entry> ScanAll() {
    const std::wstring profile = EnvPath(L"USERPROFILE");
    const std::wstring localApp = EnvPath(L"LOCALAPPDATA");
    const std::wstring appData = EnvPath(L"APPDATA");
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    const ULONGLONG nowTicks = (ULONGLONG(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    std::vector<Entry> result;
    for (Entry item : {ScanChatGPT(profile, localApp, nowTicks),
                       ScanClaude(profile, localApp, appData, nowTicks),
                       ScanAntigravity(profile, localApp, nowTicks)}) {
        if (item.installed) result.push_back(std::move(item));
    }
    return result;
}

void TriggerRefreshIfStale() {
    ULONGLONG now = GetTickCount64();
    {
        std::lock_guard lock(gate);
        if (probeActive) return;
        if (lastRefresh != 0 && now - lastRefresh < 30000) return;
    }
    bool expected = false;
    if (!refreshing.compare_exchange_strong(expected, true)) return;
    background::Run("AiUsage.TriggerRefreshIfStale", [] {
        auto fresh = ScanAll();
        {
            std::lock_guard lock(gate);
            cached = std::move(fresh);
            lastRefresh = GetTickCount64();
        }
        refreshing = false;
    });
}

}  // namespace

std::vector<Entry> Snapshot() {
    {
        std::lock_guard lock(gate);
        if (probeActive) return probeEntries;
        if (lastRefresh == 0) {
            // Fast initial synchronous population once so the first frame immediately knows which apps are installed.
            cached = ScanAll();
            lastRefresh = GetTickCount64();
            return cached;
        }
    }
    TriggerRefreshIfStale();
    std::lock_guard lock(gate);
    return cached;
}

bool HasAny() { return !Snapshot().empty(); }

std::wstring CompactSummary() {
    auto list = Snapshot();
    if (list.empty()) return {};
    // Show the highest-usage installed service concisely (e.g. "AI · Claude 24%") or compact pair.
    auto peak = std::max_element(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
        return std::max(a.usedPercent, a.weeklyPercent) < std::max(b.usedPercent, b.weeklyPercent);
    });
    std::wstring shortName = peak->service == Service::Antigravity ? L"Gemini" : peak->name;
    return shortName + L" " + std::to_wstring(peak->usedPercent) + L"%/" + std::to_wstring(peak->weeklyPercent) + L"%";
}

void OpenService(Service service) {
    for (const auto& e : Snapshot()) {
        if (e.service != service) continue;
        if (!e.launchAppId.empty()) {
            MediaCard::OpenApp(e.launchAppId);
            return;
        }
        if (!e.launchExe.empty()) {
            ShellExecuteW(nullptr, L"open", e.launchExe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
    }
}

void SetProbeEntries(const std::vector<Entry>* entries) {
    std::lock_guard lock(gate);
    if (!entries) {
        probeActive = false;
        probeEntries.clear();
    } else {
        probeActive = true;
        probeEntries = *entries;
    }
}

}  // namespace otb::ai_usage
