// --tray-overflow-test: icons of this program among Windows' hidden ones, opened, read, pressed and opened by their
// context menu through TraySession. Only its own icons are touched; of the others nothing but the count is kept.
#include "system/TrayIcons.h"

#include <shellapi.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/Json.h"
#include "core/Log.h"

namespace otb {
namespace {
constexpr UINT kIconMessage = WM_APP + 1, kNoticeMessage = WM_APP + 2;
constexpr UINT kIcons = 2;
constexpr DWORD kOpenWait = 8000, kPressWait = 3000;

struct Heard {
    int opened = 0, failed = 0, gone = 0;
    int pressed[kIcons + 1]{}, twice[kIcons + 1]{}, menus[kIcons + 1]{};
} heard;

LRESULT CALLBACK Receive(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == kNoticeMessage) {
        heard.opened += w == TraySession::kOpened;
        heard.failed += w == TraySession::kFailed;
        heard.gone += w == TraySession::kGone;
        return 0;
    }
    if (message == kIconMessage) {
        // The newer callback (version 4) has the icon in the high half of `l`, the older one in `w`.
        const bool newer = HIWORD(l) != 0;
        const UINT icon = newer ? HIWORD(l) : UINT(w), what = newer ? LOWORD(l) : UINT(l);
        if (icon <= kIcons) {
            heard.pressed[icon] += what == WM_LBUTTONUP || what == NIN_SELECT || what == NIN_KEYSELECT;
            heard.twice[icon] += what == WM_LBUTTONDBLCLK;
            heard.menus[icon] += what == WM_RBUTTONUP || what == WM_CONTEXTMENU;
        }
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

template <class Done>
bool WaitFor(DWORD most, Done done) {
    for (const ULONGLONG end = GetTickCount64() + most; GetTickCount64() < end && !done(); Sleep(5)) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    }
    return done();
}

std::wstring IconName(UINT icon) { return L"One TaskBar tray check " + std::to_wstring(icon); }
}  // namespace

bool CheckTrayOverflow() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array();
    const auto record = [&](const wchar_t* name, bool ok) {
        Json entry = Json::Object();
        entry.Set("name", Json::Of(std::wstring(name)));
        entry.Set("passed", Json::Of(ok));
        checks.Push(std::move(entry));
        passed = passed && ok;
    };
    WNDCLASSW kind{};
    kind.lpfnWndProc = Receive;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.lpszClassName = L"OneTaskBar.TrayOverflowCheck";
    RegisterClassW(&kind);
    HWND window = CreateWindowW(kind.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, kind.hInstance, nullptr);
    std::vector<NOTIFYICONDATAW> icons;
    for (UINT i = 1; i <= kIcons; ++i) {
        NOTIFYICONDATAW data{sizeof(data)};
        data.hWnd = window;
        data.uID = i;
        data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        data.uCallbackMessage = kIconMessage;
        data.hIcon = LoadIconW(nullptr, i == 1 ? IDI_WARNING : IDI_INFORMATION);
        wcsncpy(data.szTip, IconName(i).c_str(), ARRAYSIZE(data.szTip) - 1);
        bool added = Shell_NotifyIconW(NIM_ADD, &data);
        // One of each kind of callback.
        data.uVersion = i == 1 ? NOTIFYICON_VERSION : NOTIFYICON_VERSION_4;
        added = added && Shell_NotifyIconW(NIM_SETVERSION, &data);
        record(L"An icon was added", added);
        icons.push_back(data);
    }
    WaitFor(1500, [] { return false; });
    const auto open = [&](auto use) {
        heard.opened = heard.failed = heard.gone = 0;
        TraySession session(window, kNoticeMessage, 1);
        const ULONGLONG start = GetTickCount64();
        session.Open();
        WaitFor(kOpenWait, [] { return heard.opened || heard.failed || heard.gone; });
        const auto items = session.Items();
        Log("tray-check", "opened " + std::to_string(heard.opened) + ", failed " + std::to_string(heard.failed) + ", without pictures " + std::to_string(heard.gone) + ", " +
                              std::to_string(items.size()) + " icons, " + std::to_string(GetTickCount64() - start) + " ms");
        use(session, items);
        session.End();
        WaitFor(400, [] { return false; });
    };
    const auto find = [](const std::vector<TrayIconItem>& items, UINT icon) {
        const auto at = std::find_if(items.begin(), items.end(), [&](const auto& item) { return item.name.starts_with(IconName(icon)); });
        return at == items.end() ? size_t(-1) : size_t(at - items.begin());
    };
    open([&](TraySession&, const auto& items) {
        record(L"The hidden icons open", heard.opened > 0);
        for (UINT i = 1; i <= kIcons; ++i) {
            const size_t at = find(items, i);
            record(L"An icon is found by its name", at != size_t(-1));
            record(L"and has a picture", at != size_t(-1) && items[at].image.width > 4);
        }
    });
    for (UINT i = 1; i <= kIcons; ++i) {
        open([&](TraySession& session, const auto& items) {
            const size_t at = find(items, i);
            if (at != size_t(-1)) session.Invoke(at, false);
            record(L"A press reaches the program", WaitFor(kPressWait, [&] { return heard.pressed[i] > 0; }));
        });
    }
    // On Windows 11 the menu may need a key press, which a PC in use must not get from a check.
    if (FindWindowExW(FindWindowExW(FindWindowW(L"Shell_TrayWnd", nullptr), nullptr, L"TrayNotifyWnd", nullptr), nullptr, L"Button", nullptr)) {
        for (UINT i = 1; i <= kIcons; ++i) {
            open([&](TraySession& session, const auto& items) {
                const size_t at = find(items, i);
                if (at != size_t(-1)) session.Invoke(at, false, 2);
                record(L"A double press reaches the program", WaitFor(kPressWait, [&] { return heard.twice[i] == 1; }));
            });
            open([&](TraySession& session, const auto& items) {
                const size_t at = find(items, i);
                if (at != size_t(-1)) session.Invoke(at, true);
                record(L"The context menu reaches the program", WaitFor(kPressWait, [&] { return heard.menus[i] > 0; }));
            });
        }
    }
    for (auto& icon : icons) Shell_NotifyIconW(NIM_DELETE, &icon);
    DestroyWindow(window);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    std::ofstream(std::filesystem::path(DataFolder()) / L"tray-overflow.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
