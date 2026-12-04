#include "custom/WorkActivities.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <map>
#include "core/Com.h"
#include "ui/Loc.h"

namespace otb::custom {
namespace {
struct Window { HWND handle = nullptr; std::wstring title, path; };
std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}
bool Contains(const std::wstring& text, std::initializer_list<const wchar_t*> words) {
    for (const auto* word : words) if (text.find(word) != std::wstring::npos) return true;
    return false;
}
std::vector<Window> Windows() {
    std::vector<Window> result;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        if (!IsWindowVisible(window) && !IsIconic(window)) return TRUE;
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle) return TRUE;
        wchar_t path[1024]{}, title[512]{};
        DWORD length = ARRAYSIZE(path);
        const bool named = QueryFullProcessImageNameW(handle, 0, path, &length) != FALSE;
        CloseHandle(handle);
        if (!named) return TRUE;
        const auto lower = Lower(path);
        if (lower.substr(lower.find_last_of(L"\\/") + 1) != L"bandizip.exe") return TRUE;
        GetWindowTextW(window, title, ARRAYSIZE(title));
        if (!title[0]) return TRUE;
        reinterpret_cast<std::vector<Window>*>(data)->push_back({window, title, path});
        return TRUE;
    }, LPARAM(&result));
    return result;
}
double Percent(const std::wstring& text) {
    for (size_t i = 0; i < text.size(); ++i) {
        if (!iswdigit(text[i])) continue;
        size_t end = i;
        while (end < text.size() && (iswdigit(text[end]) || text[end] == L'.')) ++end;
        if (end < text.size() && text[end] == L'%') {
            const double value = wcstod(text.c_str() + i, nullptr);
            if (value >= 0 && value <= 100) return value / 100;
        }
        i = end;
    }
    return -1;
}
bool Read(IUIAutomation* automation, const Window& window, double& progress) {
    if (!automation) return false;
    const auto title = Lower(window.title);
    bool extracting = Contains(title, {L"압축 풀", L"압축풀", L"압축 푸", L"압축푸", L"extract", L"解凍", L"解压", L"解壓"});
    bool compressing = Contains(title, {L"압축하", L"압축 중", L"compressing", L"creating archive", L"圧縮中", L"正在压缩"});
    progress = Percent(title);
    Com<IUIAutomationElement> root;
    Com<IUIAutomationCondition> all;
    Com<IUIAutomationCacheRequest> cache;
    Com<IUIAutomationElementArray> found;
    if (FAILED(automation->ElementFromHandle(window.handle, root.Put())) || !root ||
        FAILED(automation->CreateTrueCondition(all.Put())) || FAILED(automation->CreateCacheRequest(cache.Put()))) return false;
    for (auto property : {UIA_NamePropertyId, UIA_ControlTypePropertyId, UIA_IsOffscreenPropertyId,
                          UIA_RangeValueValuePropertyId, UIA_RangeValueMinimumPropertyId, UIA_RangeValueMaximumPropertyId}) cache->AddProperty(property);
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, all.Get(), cache.Get(), found.Put())) || !found) return false;
    int count = 0;
    found->get_Length(&count);
    bool bar = false;
    for (int i = 0; i < count && i < 400; ++i) {
        Com<IUIAutomationElement> element;
        if (FAILED(found->GetElement(i, element.Put())) || !element) continue;
        VARIANT value{};
        if (SUCCEEDED(element->GetCachedPropertyValue(UIA_IsOffscreenPropertyId, &value)) && value.vt == VT_BOOL && value.boolVal) {
            VariantClear(&value);
            continue;
        }
        VariantClear(&value);
        int type = 0;
        element->get_CachedControlType(&type);
        if (type != UIA_ButtonControlTypeId) {
            BSTR name = nullptr;
            element->get_CachedName(&name);
            const auto text = Lower(name ? name : L"");
            SysFreeString(name);
            extracting = extracting || Contains(text, {L"압축 푸는", L"압축푸는", L"압축을 푸", L"extracting", L"解凍中", L"正在解压", L"正在解壓"});
            compressing = compressing || Contains(text, {L"compressing", L"압축하는 중", L"正在压缩"});
            if (progress < 0) progress = Percent(text);
        }
        if (type != UIA_ProgressBarControlTypeId) continue;
        bar = true;
        double values[3]{}, *out = values;
        bool range = true;
        for (auto property : {UIA_RangeValueValuePropertyId, UIA_RangeValueMinimumPropertyId, UIA_RangeValueMaximumPropertyId}) {
            VARIANT number{};
            const bool known = SUCCEEDED(element->GetCachedPropertyValue(property, &number)) && number.vt == VT_R8;
            *out++ = known ? number.dblVal : 0;
            range = range && known;
            VariantClear(&number);
        }
        if (range && values[2] > values[1] && progress < 0) progress = std::clamp((values[0] - values[1]) / (values[2] - values[1]), 0.0, 1.0);
    }
    return extracting && !compressing && (bar || progress >= 0);
}
}  // namespace

std::vector<activity::Item> BandizipItems(IUIAutomation* automation, bool enabled) {
    static ULONGLONG checked = 0;
    static std::vector<activity::Item> cached;
    static std::map<HWND, ULONGLONG> began;
    const auto now = GetTickCount64();
    if (!enabled) {
        cached.clear();
        began.clear();
        checked = 0;
        return {};
    }
    if (!checked || now - checked >= 2000) {
        checked = now;
        std::vector<activity::Item> next;
        std::map<HWND, ULONGLONG> active;
        for (const auto& window : Windows()) {
            double progress = -1;
            if (!Read(automation, window, progress) || progress >= 1) continue;
            const auto old = began.find(window.handle);
            const auto since = old == began.end() ? now : old->second;
            active[window.handle] = since;
            activity::Item item;
            item.kind = activity::Kind::Bandizip;
            item.title = loc::Say(L"반디집 압축 해제", L"Bandizip extraction", L"Bandizip 解凍", L"Bandizip 解压");
            item.detail = progress >= 0 ? std::to_wstring(int(std::round(progress * 100))) + L"% · " + window.title : window.title;
            item.progress = progress;
            item.key = L"bandizip|" + std::to_wstring(ULONG_PTR(window.handle)) + L"|" + std::to_wstring(since);
            item.icon = item.launchTarget = window.path;
            item.sourceWindow = window.handle;
            next.push_back(std::move(item));
        }
        cached = std::move(next);
        began = std::move(active);
    }
    return cached;
}
}  // namespace otb::custom
