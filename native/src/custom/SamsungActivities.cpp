#include "custom/SamsungActivities.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <map>
#include "activity/NotificationActivityPolicy.h"
#include "core/RustFeatures.h"
#include "core/Com.h"
#include "shell/AppWindows.h"
#include "core/WorkProfile.h"
#include "ui/Loc.h"

namespace otb::custom {
namespace {
std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}
bool Has(const std::wstring& text, std::initializer_list<const wchar_t*> words) {
    for (const auto* word : words) if (text.find(word) != std::wstring::npos) return true;
    return false;
}
std::wstring CachedText(IUIAutomationElement* element) {
    BSTR raw = nullptr;
    element->get_CachedName(&raw);
    std::wstring text = raw ? raw : L"";
    SysFreeString(raw);
    return text.substr(0, 256);
}
double CachedNumber(IUIAutomationElement* element, PROPERTYID property) {
    VARIANT value{};
    double number = NAN;
    if (SUCCEEDED(element->GetCachedPropertyValue(property, &value)) && value.vt == VT_R8) number = value.dblVal;
    VariantClear(&value);
    return number;
}
static std::vector<SamsungSignal> ReadSamsungElement(auto& result, auto& elements) {
    int length = 0;
    elements->get_Length(&length);
    for (int i = 0; i < length && i < 400; ++i) {
        Com<IUIAutomationElement> element;
        if (FAILED(elements->GetElement(i, element.Put())) || !element) continue;
        BOOL hidden = TRUE, enabled = FALSE;
        if (FAILED(element->get_CachedIsOffscreen(&hidden)) || hidden || FAILED(element->get_CachedIsEnabled(&enabled)) || !enabled) continue;
        SamsungSignal signal;
        signal.text = CachedText(element.Get());
        CONTROLTYPEID type = 0;
        element->get_CachedControlType(&type);
        if (type == UIA_ProgressBarControlTypeId) {
            const double value = CachedNumber(element.Get(), UIA_RangeValueValuePropertyId);
            const double low = CachedNumber(element.Get(), UIA_RangeValueMinimumPropertyId);
            const double high = CachedNumber(element.Get(), UIA_RangeValueMaximumPropertyId);
            if (std::isfinite(value) && std::isfinite(low) && std::isfinite(high) && high > low && value >= low && value <= high)
                signal.progress = (value - low) / (high - low);
        }
        if (!signal.text.empty() || signal.progress >= 0) result.push_back(std::move(signal));
    }
    return result;
}

std::vector<SamsungSignal> ReadSignals(IUIAutomation* automation, HWND window) {
    std::vector<SamsungSignal> result;
    if (!automation || !window) return result;
    Com<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(window, root.Put())) || !root) return result;
    Com<IUIAutomationCondition> wanted;
    for (const auto type : {UIA_TextControlTypeId, UIA_ProgressBarControlTypeId, UIA_ButtonControlTypeId}) {
        VARIANT value{};
        value.vt = VT_I4;
        value.lVal = type;
        Com<IUIAutomationCondition> condition;
        if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, value, condition.Put()))) return result;
        if (!wanted) wanted = condition;
        else {
            Com<IUIAutomationCondition> combined;
            if (FAILED(automation->CreateOrCondition(wanted.Get(), condition.Get(), combined.Put()))) return result;
            wanted = std::move(combined);
        }
    }
    Com<IUIAutomationCacheRequest> cache;
    if (FAILED(automation->CreateCacheRequest(cache.Put()))) return result;
    for (const auto property : {UIA_NamePropertyId, UIA_ControlTypePropertyId, UIA_IsOffscreenPropertyId, UIA_IsEnabledPropertyId,
                               UIA_RangeValueValuePropertyId, UIA_RangeValueMinimumPropertyId, UIA_RangeValueMaximumPropertyId}) cache->AddProperty(property);
    Com<IUIAutomationElementArray> elements;
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, wanted.Get(), cache.Get(), elements.Put())) || !elements) return result;
    return ReadSamsungElement(result, elements);
}
}

SamsungStatus SamsungOperation(activity::Kind kind, const std::vector<SamsungSignal>& signals) {
    SamsungStatus state;
    std::wstring connected;
    bool completed = false;
    for (const auto& signal : signals) {
        const auto text = Lower(signal.text);
        const bool terminal = Has(text, {L"전송 완료", L"수신 완료", L"보내기 완료", L"transfer complete", L"transfer finished", L"successfully sent", L"successfully received",
                                         L"연결 해제", L"연결되지", L"not connected", L"disconnected", L"취소됨", L"canceled", L"cancelled", L"실패", L"failed"});
        completed = completed || terminal;
        const bool working = !terminal && Has(text, {L"전송 중", L"전송중", L"보내는 중", L"받는 중", L"수신 중", L"연결 중", L"연결하는 중", L"동기화 중", L"로그인 중",
                                                     L"sending", L"receiving", L"transferring", L"connecting", L"syncing", L"synchronizing", L"signing in", L"logging in",
                                                     L"送信中", L"受信中", L"同期中", L"接続中", L"正在发送", L"正在接收", L"正在同步", L"正在连接"});
        if (working && state.detail.empty()) {
            state.active = true;
            state.detail = signal.text;
        }
        if (kind == activity::Kind::GalaxyConnect && !terminal &&
            (text == L"connected" || text == L"연결됨" || text == L"접속됨" || Has(text, {L"에 연결됨", L"connected to ", L"接続済み", L"已连接"}))) connected = signal.text;
        if (std::isfinite(signal.progress) && signal.progress >= 0 && signal.progress < 1) {
            state.active = true;
            state.progress = signal.progress;
        }
        if (signal.progress >= 1) completed = true;
    }
    if (!state.active && !completed && !connected.empty()) {
        state.active = true;
        state.detail = connected;
    }
    if (state.progress >= 0) {
        const auto percent = std::to_wstring(int(std::lround(state.progress * 100))) + L"%";
        state.detail = state.detail.empty() ? percent : state.detail + L" · " + percent;
    }
    return state;
}

namespace {
struct SamsungSession { ULONGLONG since; activity::Item item; };
}

static void UpdateSamsungSession(auto& automation, const Json& settings, auto& sessions, ULONGLONG& checked,
    const ULONGLONG& now) {
    checked = now;
    std::map<HWND, SamsungSession> next;
    for (const auto& window : ListAppWindows(true)) {
        activity::Kind kind;
        const char* setting = nullptr;
        if (!activity::SamsungSource(window.appId, window.executable, kind, setting) || !settings[setting].Bool(true)) continue;
        const auto status = SamsungOperation(kind, ReadSignals(automation, window.handle));
        if (!status.active) continue;
        const auto old = sessions.find(window.handle);
        const auto since = old == sessions.end() ? now : old->second.since;
        activity::Item item;
        item.kind = kind;
        item.title = loc::Copy(activity::Title(kind));
        item.detail = status.detail;
        item.progress = status.progress;
        item.running = false;
        item.key = L"samsung:" + std::to_wstring(int(kind)) + L"|" + std::to_wstring(ULONG_PTR(window.handle)) + L"|" + std::to_wstring(since);
        item.icon = item.launchTarget = window.executable;
        item.appId = window.appId;
        item.sourceWindow = window.handle;
        item.sourceStarted = window.started;
        next.emplace(window.handle, SamsungSession{since, std::move(item)});
        if (next.size() == 8) break;
    }
    sessions = std::move(next);
}

std::vector<activity::Item> SamsungItems(IUIAutomation* automation, const Json& settings) {
    WorkSpan span("samsung");
    static std::map<HWND, SamsungSession> sessions;
    static ULONGLONG checked = 0;
    const bool enabled = settings["LiveQuickShare"].Bool(true);
    if (!enabled) {
        sessions.clear();
        checked = 0;
        return {};
    }
    const auto now = GetTickCount64();
    // Stagger the initial check by 1.5 s so Samsung UIA polling does not spike alongside other pollers.
    if (!checked) {
        checked = now - 1500;
        return {};
    }
    if (now - checked >= (sessions.empty() ? otb_idle_pause(3000) : 3000)) {
        UpdateSamsungSession(automation, settings, sessions, checked, now);
    }
    std::vector<activity::Item> result;
    for (const auto& [window, session] : sessions) {
        activity::Kind kind;
        const char* setting = nullptr;
        if (IsWindow(window) && activity::SamsungSource(session.item.appId, session.item.launchTarget, kind, setting) && settings[setting].Bool(true)) result.push_back(session.item);
    }
    return result;
}
}
