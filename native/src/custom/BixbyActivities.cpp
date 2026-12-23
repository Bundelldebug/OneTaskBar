#include "custom/BixbyActivities.h"

#include <cwctype>
#include "shell/AppWindows.h"
#include "core/WorkProfile.h"
#include "ui/Loc.h"

namespace otb::custom {
namespace {
std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}
}  // namespace

const wchar_t* BixbyAppId() { return L"SAMSUNGELECTRONICSCO.LTD.Bixby_3c1yjt4zspk6g!UWPBixbyClient.App"; }

bool IsBixbyWindow(const std::wstring& appId, const std::wstring& executable) {
    const auto id = Lower(appId), path = Lower(executable);
    if (id.rfind(L"samsungelectronicsco.ltd.bixby_", 0) == 0) return true;
    const auto leaf = path.substr(path.find_last_of(L"\\/") + 1);
    return leaf == L"uwpbixbyclient.exe";
}

static void FindBixbyWindow(ULONGLONG& checked, AppWindow& window, bool& visible, const ULONGLONG& now) {
    checked = now;
    AppWindow found;
    for (const auto& candidate : ListAppWindows(false)) {
        if (!IsBixbyWindow(candidate.appId, candidate.executable)) continue;
        found = candidate;
        break;
    }
    visible = found.handle != nullptr;
    window = std::move(found);
}

std::vector<activity::Item> BixbyItems(const Json& settings, bool listening) {
    WorkSpan span("bixby");
    static ULONGLONG checked = 0, since = 0;
    static AppWindow window;
    static bool visible = false;
    if (!settings["LiveBixby"].Bool(true)) {
        checked = since = 0;
        visible = false;
        window = {};
        return {};
    }
    const auto now = GetTickCount64();
    if (!checked || now - checked >= 2000) {
        FindBixbyWindow(checked, window, visible, now);
    }
    if (!visible && !listening) {
        since = 0;
        return {};
    }
    if (!since) since = now;
    activity::Item item;
    item.kind = activity::Kind::Bixby;
    item.seconds = double(now - since) / 1000;
    item.title = loc::Say(L"빅스비", L"Bixby", L"Bixby", L"Bixby");
    item.detail = listening ? loc::Say(L"듣는 중", L"Listening", L"聞いています", L"正在聆听")
                            : loc::Say(L"실행 중", L"Active", L"実行中", L"运行中");
    item.key = L"bixby|" + std::to_wstring(since);
    item.appId = BixbyAppId();
    // The packaged app's own logo (the client .exe inside the package only has a generic icon), whether or not a window exists.
    item.icon = std::wstring(L"shell:AppsFolder\\") + BixbyAppId();
    if (visible) {
        item.launchTarget = window.executable;
        item.sourceWindow = window.handle;
        item.sourceStarted = window.started;
    }
    return {std::move(item)};
}

}  // namespace otb::custom
