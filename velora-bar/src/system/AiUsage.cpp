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

std::wstring FormatResetUnix(long long epochSeconds) {
    if (epochSeconds <= 0) return {};
    ULARGE_INTEGER li{};
    li.QuadPart = (unsigned long long)(epochSeconds + 11644473600LL) * 10000000ULL;
    FILETIME ft{li.LowPart, li.HighPart}, local{};
    SYSTEMTIME st{};
    if (!FileTimeToLocalFileTime(&ft, &local) || !FileTimeToSystemTime(&local, &st)) return {};
    wchar_t buf[32]{};
    swprintf(buf, 32, L"%02d:%02d", st.wHour, st.wMinute);
    return std::wstring(loc::Say(L"초기화 ", L"Resets ", L"リセット ", L"重置 ")) + buf;
}

long long FindJsonIntAfter(const std::string& text, size_t from, const char* key, size_t maxSpan = 220) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = text.find(needle, from);
    if (pos == std::string::npos || pos - from > maxSpan) return -1;
    pos = text.find(':', pos + needle.size());
    if (pos == std::string::npos || pos - from > maxSpan + 16) return -1;
    ++pos;
    while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t')) ++pos;
    if (pos >= text.size() || (!isdigit(static_cast<unsigned char>(text[pos])) && text[pos] != '-')) return -1;
    char* end = nullptr;
    double v = strtod(text.c_str() + pos, &end);
    if (end == text.c_str() + pos || !std::isfinite(v)) return -1;
    return (long long)std::llround(v);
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

    int exactPct = -1;
    long long resetAt = 0;
    long long recentTokens = 0;
    int recentSessions = 0;
    for (size_t i = 0; i < files.size() && i < 12; ++i) {
        if (files[i].writeTicks >= cut5h) ++recentSessions;
        std::string tail = ReadTail(files[i].path, 65536);
        if (tail.empty()) continue;
        if (exactPct < 0) {
            size_t rl = tail.rfind("\"rate_limits\"");
            if (rl != std::string::npos) {
                long long pct = FindJsonIntAfter(tail, rl, "used_percent", 260);
                if (pct >= 0 && pct <= 100) {
                    exactPct = int(pct);
                    resetAt = FindJsonIntAfter(tail, rl, "resets_at", 320);
                }
            }
        }
        if (files[i].writeTicks >= cut5h) {
            size_t tc = tail.rfind("\"total_token_usage\"");
            if (tc != std::string::npos) {
                long long tot = FindJsonIntAfter(tail, tc, "total_tokens", 260);
                if (tot > 0) recentTokens += tot;
            }
        }
    }
    if (exactPct >= 0) {
        e.usedPercent = exactPct;
        e.exactLimit = true;
        e.summary = std::to_wstring(exactPct) + L"%";
        std::wstring rst = FormatResetUnix(resetAt);
        e.detail = !rst.empty() ? rst : (recentTokens > 0 ? FormatTokens(recentTokens) : loc::T(L"5시간 한도"));
    } else {
        int est = recentTokens > 0 ? int(std::min<long long>(100, recentTokens / 15000)) : std::min(100, recentSessions * 12);
        e.usedPercent = std::clamp(est, 0, 100);
        e.summary = std::to_wstring(e.usedPercent) + L"%";
        e.detail = recentTokens > 0 ? (L"5h · " + FormatTokens(recentTokens))
                 : recentSessions > 0 ? (std::wstring(loc::T(L"최근 5시간 · 세션 ")) + std::to_wstring(recentSessions))
                 : loc::T(L"대기 중");
    }
    return e;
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
    std::vector<RecentFile> files;
    CollectRecentFiles(claudeHome + L"\\projects", L".jsonl", cut5h, 3, files);
    std::sort(files.begin(), files.end(), [](const RecentFile& a, const RecentFile& b) { return a.writeTicks > b.writeTicks; });

    long long totalTokens = 0;
    int turns = 0;
    for (size_t i = 0; i < files.size() && i < 16; ++i) {
        std::string chunk = ReadTail(files[i].path, 131072);
        size_t pos = 0;
        while ((pos = chunk.find("\"usage\":", pos)) != std::string::npos) {
            long long inTok = FindJsonIntAfter(chunk, pos, "input_tokens", 160);
            long long outTok = FindJsonIntAfter(chunk, pos, "output_tokens", 200);
            if (inTok > 0 || outTok > 0) {
                totalTokens += std::max<long long>(0, inTok) + std::max<long long>(0, outTok);
                ++turns;
            }
            pos += 8;
        }
    }
    // Claude Pro/Max uses a rolling 5-hour window (~45 standard turns or ~400K direct tokens per 5h baseline).
    int pctByTurns = turns * 100 / 45;
    int pctByTok = int(totalTokens / 4000);
    e.usedPercent = std::clamp(std::max(pctByTurns, pctByTok), 0, 100);
    e.summary = std::to_wstring(e.usedPercent) + L"%";
    if (turns > 0) {
        e.detail = L"5h · " + std::to_wstring(turns) + loc::T(L"회 · ") + FormatTokens(totalTokens);
    } else {
        e.detail = loc::T(L"최근 5시간 사용 없음");
    }
    return e;
}

Entry ScanAntigravity(const std::wstring& profile, const std::wstring& localApp, ULONGLONG nowTicks) {
    Entry e;
    e.service = Service::Antigravity;
    e.name = L"Antigravity";
    e.color = 0x4285F4;
    const std::wstring agyDir = profile + L"\\.gemini\\antigravity";
    const std::wstring agyExe = localApp + L"\\Programs\\Antigravity\\Antigravity.exe";
    e.installed = PathExists(agyDir) || PathExists(agyExe) || HasAppsFolderItem(L"Electron.App.Antigravity");
    if (!e.installed) return e;
    if (PathExists(agyExe)) e.launchExe = agyExe;
    else e.launchAppId = L"Electron.App.Antigravity";

    const ULONGLONG cut5h = nowTicks > 5ULL * 3600ULL * 10000000ULL ? nowTicks - 5ULL * 3600ULL * 10000000ULL : 0;
    std::vector<RecentFile> convs, brains;
    CollectRecentFiles(agyDir + L"\\conversations", L"", cut5h, 1, convs);
    CollectRecentFiles(agyDir + L"\\brain", L".jsonl", cut5h, 3, brains);
    long long bytes5h = 0;
    for (const auto& f : convs) {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        if (GetFileAttributesExW(f.path.c_str(), GetFileExInfoStandard, &d))
            bytes5h += (static_cast<long long>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
    }
    int activeConvs = int(convs.size());
    int estPct = std::clamp(std::max(activeConvs * 14, int(bytes5h / 450000LL)), 0, 100);
    e.usedPercent = estPct;
    e.summary = std::to_wstring(estPct) + L"%";
    if (activeConvs > 0) {
        e.detail = std::wstring(loc::T(L"5h · 대화 ")) + std::to_wstring(activeConvs) + loc::T(L"개");
    } else {
        e.detail = loc::T(L"최근 5시간 사용 없음");
    }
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
    std::thread([] {
        auto fresh = ScanAll();
        {
            std::lock_guard lock(gate);
            cached = std::move(fresh);
            lastRefresh = GetTickCount64();
        }
        refreshing = false;
    }).detach();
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
    auto peak = std::max_element(list.begin(), list.end(), [](const Entry& a, const Entry& b) { return a.usedPercent < b.usedPercent; });
    std::wstring shortName = peak->service == Service::Antigravity ? L"AGY" : peak->name;
    return shortName + L" " + std::to_wstring(peak->usedPercent) + L"%";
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
