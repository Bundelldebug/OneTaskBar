#include "custom/WorkActivities.h"
#include "custom/AssistantPolicy.h"
#include "system/AutomationClient.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cwctype>
#include "core/RustFeatures.h"
#include "core/Com.h"
#include "shell/AppWindows.h"
#include "core/WorkProfile.h"
#include "ui/Loc.h"

namespace otb::custom {
namespace {
using assistant_policy::Desktop;
struct Client { activity::Kind kind; const wchar_t* name; const wchar_t* exe; const char* setting; Desktop desktop = Desktop::None; };
constexpr Client clients[] = {{activity::Kind::Antigravity, L"Antigravity", L"antigravity.exe", "LiveAntigravity"},
                              {activity::Kind::ChatGPT, L"ChatGPT", L"chatgpt.exe", "LiveChatGPT"},
                              {activity::Kind::Gemini, L"Gemini", L"gemini.exe", "LiveGemini"},
                              {activity::Kind::Strata, L"Strata", L"strata-desktop.exe", "LiveStrata", Desktop::Strata},
                              {activity::Kind::LMStudio, L"LM Studio", L"lm studio.exe", "LiveLMStudio", Desktop::LMStudio},
                              {activity::Kind::OpenCode, L"OpenCode", L"opencode.exe", "LiveOpenCode", Desktop::OpenCode}};
constexpr int clientCount = int(std::size(clients));
std::atomic<unsigned> desktopBusyMask{0};
std::array<std::atomic<ULONGLONG>, clientCount> signals{};
std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}
std::wstring Leaf(const std::wstring& path) { return path.substr(path.find_last_of(L"\\/") + 1); }
int Identify(const std::wstring& path, const std::wstring& appId = L"") {
    const auto leaf = Lower(Leaf(path)), id = Lower(appId);
    const auto desktop = assistant_policy::Identify(leaf, id);
    for (int i = 0; i < clientCount; ++i) {
        if (leaf == clients[i].exe || (desktop != Desktop::None && clients[i].desktop == desktop)) return i;
        if (i == 0 && id == L"electron.app.antigravity") return i;
        if (i == 1 && (id.rfind(L"openai.codex_", 0) == 0 || id.rfind(L"openai.chatgpt-desktop_", 0) == 0)) return i;
        if (i == 2 && id == L"com.google.gemini.windows") return i;
    }
    return -1;
}
bool Contains(const std::wstring& text, std::initializer_list<const wchar_t*> words) {
    for (const auto* word : words) if (text.find(word) != std::wstring::npos) return true;
    return false;
}
// Chromium accessibility providers may expose the DOM class on an ancestor rather than the
// button itself. Inspect only IDs/classes on a bounded ancestor walk, never editor or transcript values.
bool InComposer(IUIAutomation* automation, IUIAutomationElement* button) {
    Com<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_RawViewWalker(walker.Put())) || !walker) return false;
    Com<IUIAutomationElement> parent;
    if (FAILED(walker->GetParentElement(button, parent.Put()))) return false;
    for (int depth = 0; parent && depth < 8; ++depth) {
        CONTROLTYPEID type = 0;
        parent->get_CurrentControlType(&type);
        if (type == UIA_WindowControlTypeId || type == UIA_DocumentControlTypeId) return false;
        BSTR cls = nullptr, id = nullptr;
        parent->get_CurrentClassName(&cls);
        parent->get_CurrentAutomationId(&id);
        const bool composer = assistant_policy::ComposerMarker(Lower(cls ? cls : L"")) ||
                              assistant_policy::ComposerMarker(Lower(id ? id : L""));
        SysFreeString(cls);
        SysFreeString(id);
        if (composer) return true;
        Com<IUIAutomationElement> next;
        if (FAILED(walker->GetParentElement(parent.Get(), next.Put()))) break;
        parent = std::move(next);
    }
    return false;
}
static bool HasActiveComposer(auto& automation, auto& desktop, auto& button, auto& raw, const std::wstring& text,
    const std::wstring& id) {
    // A hidden/minimized window can legitimately still be generating. Only enabled explicit
    // response controls count; generic Stop must additionally belong to the chat composer.
    raw = nullptr;
    button->get_CachedHelpText(&raw);
    const auto help = Lower(raw ? raw : L"");
    SysFreeString(raw);
    bool composer = false;
    if ((desktop == Desktop::OpenCode || desktop == Desktop::Strata) && assistant_policy::PlainStop(text)) {
        raw = nullptr;
        button->get_CachedClassName(&raw);
        const auto cls = Lower(raw ? raw : L"");
        SysFreeString(raw);
        // Strata names its chat button composer-stop; its model download, benchmark and
        // time-skip panels have other Stop buttons. OpenCode groups its button under group/composer.
        composer = assistant_policy::ComposerMarker(id) || assistant_policy::ComposerMarker(cls) ||
                   InComposer(automation, button.Get());
    }
    if (assistant_policy::Working(desktop, text, id, help, true, composer)) return true;
    return false;
}

static bool HasAnsweringButton(auto& automation, auto& desktop, auto& found) {
    int count = 0;
    found->get_Length(&count);
    for (int i = 0; i < count && i < 600; ++i) {
        Com<IUIAutomationElement> button;
        if (FAILED(found->GetElement(i, button.Put())) || !button) continue;
        VARIANT enabled{};
        const bool knownEnabled = SUCCEEDED(button->GetCachedPropertyValue(UIA_IsEnabledPropertyId, &enabled)) && enabled.vt == VT_BOOL;
        if ((desktop != Desktop::None && !knownEnabled) || (knownEnabled && !enabled.boolVal)) {
            VariantClear(&enabled);
            continue;
        }
        VariantClear(&enabled);
        BSTR raw = nullptr;
        button->get_CachedName(&raw);
        const auto text = Lower(raw ? raw : L"");
        SysFreeString(raw);
        raw = nullptr;
        button->get_CachedAutomationId(&raw);
        const auto id = Lower(raw ? raw : L"");
        SysFreeString(raw);
        if (desktop != Desktop::None) {
            if (HasActiveComposer(automation, desktop, button, raw, text, id)) return true;
            continue;
        }
        if (Contains(text, {L"dictation", L"record", L"voice", L"speech", L"audio", L"microphone", L"terminal", L"debug", L"음성", L"녹음", L"터미널", L"읽기"})) continue;
        if (Contains(text, {L"stop generating", L"stop responding", L"stop response", L"stop streaming", L"cancel response", L"cancel generation", L"stop agent", L"cancel agent",
                            L"생성 중지", L"응답 중지", L"답변 중지", L"생성중지", L"응답중지", L"생성 중단", L"응답 중단", L"生成を停止", L"応答を停止", L"停止生成", L"停止回答"})) return true;
        const bool generic = text == L"stop" || text == L"중지" || text == L"停止";
        if (!generic && text != L"cancel" && text != L"취소" && !Contains(id, {L"cancel", L"stop"})) continue;
        // Asked last: walking up the tree is a call into the other program for every step.
        if (Contains(id, {L"chat", L"agent", L"response", L"generat", L"composer"}) || InComposer(automation, button.Get())) return true;
    }
    return false;
}

bool Answering(IUIAutomation* automation, HWND window, bool agent, Desktop desktop) {
    if (!automation || !window) return false;
    Com<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(window, root.Put())) || !root) return false;
    VARIANT type{};
    type.vt = VT_I4;
    type.lVal = UIA_ButtonControlTypeId;
    Com<IUIAutomationCondition> buttons;
    Com<IUIAutomationCacheRequest> cache;
    Com<IUIAutomationElementArray> found;
    if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, type, buttons.Put())) ||
        FAILED(automation->CreateCacheRequest(cache.Put()))) return false;
    for (auto property : {UIA_NamePropertyId, UIA_AutomationIdPropertyId, UIA_IsEnabledPropertyId}) cache->AddProperty(property);
    if (desktop != Desktop::None) {
        cache->AddProperty(UIA_HelpTextPropertyId);
        cache->AddProperty(UIA_ClassNamePropertyId);
    }
    // Every name and id HasAnsweringButton goes by has one of these in it.
    if (desktop == Desktop::None)
        if (auto stops = ButtonsNaming(automation, {L"stop", L"cancel", L"중지", L"중단", L"취소", L"停止"}, {L"stop", L"cancel"})) buttons = std::move(stops);
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, buttons.Get(), cache.Get(), found.Put())) || !found) return false;
    return HasAnsweringButton(automation, desktop, found);
}
std::wstring Caption(std::wstring title, const wchar_t* name) {
    for (const auto* separator : {L" - ", L" – ", L" | "}) {
        const auto tail = std::wstring(separator) + name;
        if (title.size() >= tail.size() && title.compare(title.size() - tail.size(), tail.size(), tail) == 0) title.resize(title.size() - tail.size());
    }
    return title.empty() || Lower(title) == Lower(name) ? name : std::wstring(name) + L" · " + title;
}
std::wstring Elapsed(double seconds) {
    const bool minutes = seconds >= 60;
    std::wstring text = minutes ? loc::Say(L"%d분째 응답 중", L"Responding for %d min", L"%d 分応答中", L"已响应 %d 分钟")
                        : loc::Say(L"%d초째 응답 중", L"Responding for %d s", L"%d 秒応答中", L"已响应 %d 秒");
    text.replace(text.find(L"%d"), 2, std::to_wstring((long long)(minutes ? seconds / 60 : seconds)));
    return text;
}
// Antigravity's chat is a web view whose stop button has no stable name for UI Automation, but the agent writes every
// step into its conversation database (%USERPROFILE%\.gemini\antigravity\conversations\*.db / *.db-wal) while it works.
// A change of the newest write time there, kept for 8 s after the last one (long tool steps write nothing), says it is
// answering. The first look only takes the baseline, so files from an earlier session do not count.
constexpr ULONGLONG kAntigravityWindowMs = 8000;
constexpr ULONGLONG kAntigravityWindowTicks = kAntigravityWindowMs * 10000ULL;
ULONGLONG antigravityNewest = 0, antigravityPrevLatest = 0, antigravityChanged = 0;
bool antigravityKnown = false;  // false while no Antigravity window exists: the next look is a baseline again
bool AntigravityWriting(ULONGLONG now) {
    auto& newest = antigravityNewest;
    auto& prevLatest = antigravityPrevLatest;
    auto& changed = antigravityChanged;
    auto& known = antigravityKnown;
    const wchar_t* profile = _wgetenv(L"USERPROFILE");
    if (!profile || !*profile) return false;
    const std::wstring folder = std::wstring(profile) + L"\\.gemini\\antigravity\\conversations\\";
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileExW((folder + L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    ULONGLONG latest = 0;
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const ULONGLONG time = (ULONGLONG(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
            latest = std::max(latest, time);
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    if (latest > newest) {
        if (known) {
            prevLatest = newest;
            changed = now;
        }
        newest = latest;
    }
    known = true;
    // Measure actual file timestamp spacing (FILETIME 100ns ticks) so slower polling intervals do not drop real bursts.
    return changed && prevLatest && (newest - prevLatest < kAntigravityWindowTicks) && (now - changed < kAntigravityWindowMs);
}
struct Session { bool answering = false, stale = false, exact = false; ULONGLONG since = 0; AppWindow window; };
}  // namespace

static void UpdateAssistantSession(auto& automation, const ULONGLONG& now, auto& windows, int& index, auto& session) {
    AppWindow selected, first;
    session.exact = false;
    bool answering = false;
    for (const auto& window : windows) {
        if (!first.handle) first = window;
        if (Answering(automation, window.handle, index == 0, clients[index].desktop)) {
            selected = window;
            session.exact = true;
            answering = true;
            break;
        }
    }
    if (index == 0 && first.handle) {
        const bool writing = AntigravityWriting(now);
        if (!answering && writing) {
            selected = first;
            answering = true;
        }
    } else if (index == 0) {
        antigravityKnown = false;
        antigravityChanged = 0;
        antigravityPrevLatest = 0;
    }
    if (clients[index].desktop == Desktop::None && session.answering && signals[size_t(index)].load() > session.since) {
        session.stale = true;
        session.answering = false;
    }
    if (session.stale) {
        if (!answering || selected.handle == GetForegroundWindow()) session.stale = false;
        else answering = false;
    }
    if (answering) session.since = assistant_policy::SessionStart(now, session.since, session.answering, selected.handle == session.window.handle);
    session.answering = answering;
    session.window = std::move(selected);
}

static std::vector<activity::Item> AppendAssistantActivity(const Json& settings, auto& sessions, const ULONGLONG& now) {
    unsigned busy = 0;
    std::vector<activity::Item> result;
    for (int i = 0; i < clientCount; ++i) {
        const auto& session = sessions[i];
        if (!session.answering || !settings[clients[i].setting].Bool(true)) continue;
        activity::Item item;
        item.kind = clients[i].kind;
        item.seconds = double(now - session.since) / 1000;
        if (clients[i].desktop != Desktop::None) busy |= 1u << i;
        item.title = clients[i].desktop != Desktop::None ? clients[i].name : Caption(session.window.title, clients[i].name);
        item.counts = 1;
        item.measured = now;
        item.wording = Elapsed;
        item.detail = Elapsed(item.seconds);
        item.key = Lower(clients[i].name) + L"|" + std::to_wstring(session.since) + L"|" + std::to_wstring(ULONG_PTR(session.window.handle));
        item.icon = item.launchTarget = session.window.executable;
        item.appId = session.window.appId;
        item.sourceWindow = session.window.handle;
        item.sourceStarted = session.exact ? session.window.started : 0;
        result.push_back(std::move(item));
    }
    desktopBusyMask.store(busy, std::memory_order_relaxed);
    return result;
}

std::vector<activity::Item> AssistantItems(IUIAutomation* automation, const Json& settings) {
    WorkSpan span("assistants");
    static std::array<Session, clientCount> sessions;
    static ULONGLONG checked = 0;
    bool enabled = false;
    for (const auto& client : clients) enabled = enabled || settings[client.setting].Bool(true);
    if (!enabled) {
        sessions = {};
        desktopBusyMask.store(0, std::memory_order_relaxed);
        checked = 0;
        return {};
    }
    const auto now = GetTickCount64();
    const bool answering = std::any_of(sessions.begin(), sessions.end(), [](const auto& session) { return session.answering; });
    if (!checked || now - checked >= (answering ? 3000 : otb_idle_pause(3000))) {
        // Its second look comes two seconds early: from then on it does not fall into the second Claude is read in.
        checked = checked ? now : now - 2000;
        // Classify each window once, preserving front-to-back order for each client.
        std::array<std::vector<AppWindow>, clientCount> windows;
        for (auto& window : ListAppWindows(true)) {
            const int client = Identify(window.executable, window.appId);
            if (client >= 0) windows[client].push_back(std::move(window));
        }
        for (int i = 0; i < clientCount; ++i) {
            auto& session = sessions[i];
            if (!settings[clients[i].setting].Bool(true)) {
                session = {};
                continue;
            }
            UpdateAssistantSession(automation, now, windows[i], i, session);
        }
    }
    return AppendAssistantActivity(settings, sessions, now);
}

bool AssistantIndeterminate(const std::wstring& program) {
    const auto mask = desktopBusyMask.load(std::memory_order_relaxed);
    if (!mask) return false;
    for (int i = 0; i < clientCount; ++i)
        if ((mask & (1u << i)) && program == clients[i].exe) return true;
    return false;
}

void NoteAssistantAttention(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return;
    wchar_t path[1024]{};
    DWORD length = ARRAYSIZE(path);
    const int client = QueryFullProcessImageNameW(handle, 0, path, &length) ? Identify(path) : -1;
    CloseHandle(handle);
    if (client >= 0) signals[size_t(client)] = GetTickCount64();
}
void NoteAssistantNotification(const std::wstring& appId) {
    const auto id = Lower(appId);
    const auto exact = Identify(L"", appId);
    for (int i = 0; i < clientCount; ++i) {
        if (exact == i || (clients[i].desktop == Desktop::None && id.find(Lower(clients[i].name)) != std::wstring::npos)) signals[size_t(i)] = GetTickCount64();
    }
}
bool OpenWorkActivity(const activity::Item& item) {
    if (item.kind != activity::Kind::Antigravity && item.kind != activity::Kind::ChatGPT && item.kind != activity::Kind::Gemini &&
        item.kind != activity::Kind::Strata && item.kind != activity::Kind::LMStudio && item.kind != activity::Kind::OpenCode &&
        item.kind != activity::Kind::GalaxyConnect && item.kind != activity::Kind::QuickShare && item.kind != activity::Kind::InternetHelper &&
        item.kind != activity::Kind::Bixby) return false;
    if (item.sourceWindow && IsWindow(item.sourceWindow)) {
        DWORD process = 0;
        GetWindowThreadProcessId(item.sourceWindow, &process);
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        wchar_t path[1024]{};
        DWORD length = ARRAYSIZE(path);
        const bool same = handle && QueryFullProcessImageNameW(handle, 0, path, &length) && Lower(path) == Lower(item.launchTarget);
        if (handle) CloseHandle(handle);
        if (same) {
            ActivateWindow(item.sourceWindow);
            return true;
        }
    }
    if (!item.appId.empty() || !item.launchTarget.empty()) LaunchApp(item.appId, item.launchTarget);
    return true;
}
}  // namespace otb::custom
