#include "settings/SettingsActions.h"
#include "system/SoftwareUpdate.h"

#include "shell/AdminSupport.h"
#include "shell/DesktopMenuEntry.h"
#include "shell/LogonTask.h"
#include "shell/AppControl.h"
#include "shell/Maintenance.h"
#include "shell/OutsideRun.h"
#include "shell/PackageIdentity.h"
#include "ui/Loc.h"

#include <windows.h>
#include <commdlg.h>
#include <shellscalingapi.h>

#include <optional>
#include <thread>

#include "core/Background.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/RustFeatures.h"
#include "desktop/DesktopWidgets.h"
#include "desktop/WidgetScreens.h"
#include "dock/Dock.h"
#include "launcher/NoticePanel.h"
#include "settings/Backup.h"
#include "settings/SettingsWindow.h"
#include "shell/DataStore.h"
#include "shell/Takeover.h"
#include "system/GoogleTasks.h"
#include "system/SoundFile.h"
#include "system/Weather.h"
#include "system/WallpaperPreset.h"
#include "ui/Draw.h"

namespace otb {

namespace {

std::wstring ApplyWallpaper(SettingsWindow* window) {
    Json settings;
    if (!data::Load(L"settings.json", settings))
        return L"설정을 읽지 못했습니다";
    std::wstring desktop = settings["PresetDesktopWallpaper"].String(), lock = settings["PresetLockScreen"].String();
    if (desktop.empty() && lock.empty())
        return L"저장한 프리셋이 없습니다";
    if (!window)
        return L"설정 창을 찾지 못했습니다";
    background::Run("SettingsActions.ApplyWallpaper", [window, desktop, lock] {
        std::wstring result = wallpaper::Apply(desktop, lock);
        window->Post([window, result] { window->Say(result); });
    });
    return L"프리셋을 적용하는 중입니다";
}

std::wstring Preview(const char* fileKey) {
    Json settings;
    data::Load(L"settings.json", settings);
    std::wstring file = settings[fileKey].String();
    if (file.empty()) return L"선택한 파일 없음";
    return sound::Play(file) ? L"" : L"선택한 소리 파일을 재생하지 못했습니다. WAV 또는 MP3 파일을 선택해 주세요.";
}

// What the app says about itself in a report: its version, the screens, and the switches and numbers of its settings.
// Texts of the settings (places, names, files) stay out.
std::wstring SaveFaultReport() {
    std::string head = "One TaskBar " + Narrow(update::Detail() + L" " + update::Architecture()) + "\r\n";
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM target) -> BOOL {
        MONITORINFO info{sizeof(info)};
        UINT dpi = 96, same = 96;
        GetMonitorInfoW(monitor, &info);
        GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &same);
        *reinterpret_cast<std::string*>(target) += "Screen " + std::to_string(info.rcMonitor.right - info.rcMonitor.left) + "x" + std::to_string(info.rcMonitor.bottom - info.rcMonitor.top) +
            " at " + std::to_string(dpi * 100 / 96) + " %" + (info.dwFlags & MONITORINFOF_PRIMARY ? ", main" : "") + "\r\n";
        return TRUE;
    }, reinterpret_cast<LPARAM>(&head));
    const Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    head += "\r\nSettings\r\n";
    for (const auto& [key, value] : settings.Members()) {
        // Where the user is stays out too.
        if ((value.Type() != Json::Kind::Bool && value.Type() != Json::Kind::Number) || key.find("Latitude") != std::string::npos || key.find("Longitude") != std::string::npos) continue;
        head += key + " = " + value.Serialize() + "\r\n";
    }
    const std::wstring words(head.begin(), head.end()), log = DataFolder() + L"\\native.log";
    const std::wstring path = rust::Take(otb_fault_report(words.data(), words.size(), log.data(), log.size()));
    if (path.empty()) return loc::Say(L"보고서를 저장하지 못했습니다", L"The report could not be saved", L"レポートを保存できませんでした", L"无法保存报告");
    shell::ShowInFolder(path);
    return loc::Say(L"다운로드 폴더에 저장했습니다. 아무 데도 전송하지 않으며, 내용을 확인한 뒤 직접 보내면 됩니다", L"Saved to Downloads. Nothing was sent: look it through and send it yourself",
                    L"ダウンロード フォルダーに保存しました。送信はしていません。内容を確認してからご自身で送ってください", L"已保存到下载文件夹。没有发送任何内容，请查看后自行发送");
}

// C# One TaskBar left beside this one: asked first, then removed by a plain copy while this app keeps running.
std::wstring RemoveClassic(SettingsWindow* window) {
    if (!window)
        return L"";
    const std::wstring question = loc::T(L"이전 C# 버전을 삭제할까요? 설정, 고정한 앱, 위젯 배치는 그대로 남습니다.");
    if (MessageBoxW(window->Handle(), question.c_str(), L"One TaskBar", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
        return L"";
    auto post = window->Poster();
    background::Run("SettingsActions.RemoveClassic", [window, post] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        outside::Result result = outside::Run(L"--remove-classic", 180);
        if (SUCCEEDED(com)) CoUninitialize();
        post([window, result] {
            window->Reload();
            window->Say(loc::T(result == outside::Result::kDone        ? L"이전 C# 버전을 삭제했습니다"
                          : result == outside::Result::kCancelled ? L"삭제를 취소했습니다"
                                                                  : L"이전 C# 버전을 삭제하지 못했습니다. C# 버전을 종료한 뒤 다시 시도해 주세요"));
        });
    });
    return L"이전 C# 버전을 삭제하는 중입니다";
}

}  // namespace

std::wstring RestartApp(bool replace, const wchar_t* extra) {
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return L"다시 시작하지 못했습니다";
    std::wstring quoted = L"\"" + std::wstring(path) + L"\"";
    logon::Update(replace);
    std::wstring line = quoted + (replace ? L" --replace" : L"") + extra + L" --after " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(path, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        Log("settings", "restart failed " + std::to_string(GetLastError()));
        return L"다시 시작하지 못했습니다";
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    PostQuitMessage(0);
    return L"";
}

std::wstring LinkNotifications(NoticePanel* notices) {
    // With the identity only Windows' consent is left: ask for it, and show its settings page.
    if (identity::Current()) {
        if (notices) notices->RequestAccess();
        shell::Open(L"ms-settings:privacy-notifications");
        return L"";
    }
    HWND control = FindWindowW(AppControl::kClass, nullptr);
    const bool supported = maintenance::WindowsLinksNotifications();
    if (!supported || !maintenance::CanLinkNotifications() || !control) {
        const wchar_t* line = supported ? L"설치 프로그램으로 설치한 One TaskBar에서만 Windows 알림을 연결할 수 있습니다"
                                        : L"Windows 알림 연결은 Windows 11에서만 쓸 수 있습니다";
        if (!notices) MessageBoxW(nullptr, loc::T(line).c_str(), L"One TaskBar", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return line;
    }
    maintenance::BeginLinkNotifications(control, AppControl::kLinkedMessage);
    return L"Windows 확인을 기다립니다";
}

// Nothing when the name is not one of the reminders' actions.
static std::optional<std::wstring> ApplyReminderAction(auto& app, const std::string& name) {
    if (name == "reminders-add") {
        HWND owner = app.window ? app.window->Handle() : nullptr;
        if (google_tasks::PromptAdd(owner)) {
            if (app.window) app.window->Reload();
            return L"새 리마인더를 추가했습니다";
        }
        return L"";
    }
    if (name == "reminders-connect") {
        SettingsWindow* win = app.window;
        google_tasks::BeginConnect([win](std::wstring message) {
            if (!win) return;
            win->Post([win, msg = std::move(message)] {
                win->Reload();
                win->Say(msg);
            });
        });
        return L"브라우저에서 Google 로그인을 진행해 주세요…";
    }
    if (name == "reminders-sync") {
        SettingsWindow* win = app.window;
        google_tasks::SyncAsync([win](std::wstring message) {
            if (!win) return;
            win->Post([win, msg = std::move(message)] {
                win->Reload();
                win->Say(msg);
            });
        });
        return L"Google Tasks와 동기화하는 중입니다…";
    }
    if (name == "reminders-disconnect") {
        google_tasks::Disconnect();
        if (app.window) app.window->Reload();
        return L"Google Tasks 연결을 해제했습니다";
    }
    return std::nullopt;
}

static std::wstring PickBackup(SettingsWindow* window, bool save) {
    wchar_t path[MAX_PATH * 2] = L"";
    if (save) wcsncpy(path, backup::Name().c_str(), ARRAYSIZE(path) - 1);
    const std::wstring heading = loc::T(save ? L"설정 백업" : L"설정 복원");
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = window->Handle();
    dialog.lpstrTitle = heading.c_str();
    dialog.lpstrFilter = L"One TaskBar (*.json)\0*.json\0";
    dialog.lpstrDefExt = L"json";
    dialog.lpstrFile = path;
    dialog.nMaxFile = ARRAYSIZE(path);
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) ? path : L"";
}

static std::wstring SaveBackup(SettingsWindow* window) {
    const std::wstring path = window ? PickBackup(window, true) : L"";
    if (path.empty()) return L"";
    return backup::Save(path) ? L"설정을 백업했습니다" : L"백업 파일을 저장하지 못했습니다";
}

static std::wstring RestoreBackup(SettingsWindow* window, bool replace) {
    const std::wstring path = window ? PickBackup(window, false) : L"";
    if (path.empty()) return L"";
    const std::wstring question = loc::T(L"지금 설정, 고정한 앱, 앱 폴더, 위젯 배치, 저장한 창 배치와 상용구를 백업 파일의 내용으로 바꾸고 One TaskBar를 다시 시작할까요?");
    if (MessageBoxW(window->Handle(), question.c_str(), L"One TaskBar", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return L"";
    switch (backup::Restore(path)) {
    case backup::Result::kNotBackup: return L"One TaskBar 백업 파일이 아닙니다";
    case backup::Result::kFailed: return L"설정을 복원하지 못했습니다. 이전 설정을 그대로 사용합니다";
    default: return RestartApp(replace, L"");
    }
}

static std::wstring ApplyWidgetAction(auto& app, const std::string& name, int& value, auto& widgets) {
    if (name == "icon-editor") {
        if (app.iconEditor) app.iconEditor();
        return L"";
    }
    if (name == "wallpaper-apply") return ApplyWallpaper(app.window);
    if (name == "notification-access") return LinkNotifications(app.notices);
    if (name == "remove-classic") return RemoveClassic(app.window);
    if (name == "fault-report") return SaveFaultReport();
    if (name == "backup-save") return SaveBackup(app.window);
    if (name == "backup-restore") return RestoreBackup(app.window, app.replacing);
    if (name == "sound-notification") return Preview("NotificationSoundFile");
    if (name == "sound-charge") return Preview("ChargeSoundFile");
    const auto widgetMonitor = [&] {
        Json prefs;
        data::Load(L"settings.json", prefs);
        return prefs["WidgetSettingsMonitor"].String();
    };
    if (name == "widgets-add") {
        if (!widgets) return L"바탕화면 위젯이 꺼져 있습니다";
        const auto screens = ReadWidgetScreens();
        int screen = FindWidgetScreen(screens, widgetMonitor());
        if (screen < 0) {
            return L"연결되지 않은 디스플레이";
        }
        const RECT work = screens[size_t(screen)].work;
        return widgets->OpenGallery(POINT{(work.left + work.right) / 2, (work.top + work.bottom) / 2}) ? L"" : L"C# One TaskBar이 실행 중이라 저장하지 않습니다";
    }
    if (name == "widgets-arrange") return widgets && widgets->ArrangeNow(widgetMonitor()) ? L"위젯을 정리했습니다" : L"바탕화면 위젯이 꺼져 있습니다";
    if (name == "widgets-default") return widgets && widgets->ResetDefault(widgetMonitor()) ? L"기본 배치로 바꿨습니다" : L"바탕화면 위젯이 꺼져 있습니다";
    if (name == "fullscreen-media") {
        if (app.fullscreenMedia) app.fullscreenMedia();
        return L"";
    }
    if (auto done = ApplyReminderAction(app, name)) return *done;
    if (name == "releases") shell::Open(L"https://github.com/Bundelldebug/OneTaskBar/releases");
    if (name == "feedback") shell::Open(update::FeedbackAddress(value).c_str());
    return L"";
}

std::wstring SettingsAction(const SettingsApp& app, const std::string& name, int value) {
    DesktopWidgets* widgets = app.widgets ? app.widgets() : nullptr;
    if (name == "replace") return (value != 0) == app.replacing ? L"" : RestartApp(value != 0, L" --settings");
    if (name == "quit") {
        PostQuitMessage(0);
        return L"";
    }
    if (name == "autohide") {
        takeover::SetAutoHide(value != 0);
        if (app.dock && app.replacing) app.dock->SetAutoHide(value != 0);
        return L"";
    }
    return ApplyWidgetAction(app, name, value, widgets);
}

std::wstring ChangeOutside(SettingsWindow& window, const std::string& name, bool on) {
    bool administrator = name == "admin";
    if (!administrator) data::EditPreferences([on](Json& data) { data.Set("DesktopMenuEntry", Json::Of(on)); });
    SettingsWindow* owner = &window;
    auto post = window.Poster();
    background::Run("SettingsActions.ChangeOutside", [owner, post, administrator, on] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::wstring message = administrator ? admin::Set(on) : menu_entry::Set(on);
        if (SUCCEEDED(com)) CoUninitialize();
        post([owner, message] {
            owner->Reload();
            owner->Say(message);
        });
    });
    return administrator ? L"Windows 확인을 기다립니다" : L"";
}

void CheckForUpdate(
SettingsWindow& window, bool betas, std::function<void(const std::wstring&)> done) {
    auto post = window.Poster();
    background::Run("SettingsActions.CheckForUpdate", [post, betas, done] {
        std::wstring line = update::Check(betas);
        post([line, done] { done(line); });
    });
}

void InstallUpdate(SettingsWindow& window, std::function<void(const std::wstring&, bool done)> report) {
    auto post = window.Poster();
    background::Run("SettingsActions.InstallUpdate", [post, report] {
        auto say = [post, report](const std::wstring& text, bool done) { post([report, text, done] { report(text, done); }); };
        update::Offer offer = update::Pending();
        if (!update::Download(offer, update::SetupFile(), [&say](int percent) { say(L"업데이트를 내려받는 중 " + std::to_wstring(percent) + L"%", false); })) {
            say(L"업데이트를 내려받지 못했거나 파일이 릴리스와 일치하지 않아 설치하지 않았습니다.", true);
            return;
        }
        say(L"설치를 시작합니다. 잠시 후 앱이 다시 시작됩니다.", false);
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        outside::Result result = outside::Run(L"--install-update " + std::wstring(offer.sha256.begin(), offer.sha256.end()), 60);
        if (SUCCEEDED(com)) CoUninitialize();
        // The setup program may close this app before its answer is read.
        if (result != outside::Result::kDone) say(L"설치를 시작하지 못했습니다. 릴리스 페이지에서 받아 주세요.", true);
    });
}

void FindWeatherPlace(SettingsWindow& window, const std::wstring& typed, std::function<void(const std::wstring&)> done) {
    std::wstring name = typed;
    while (!name.empty() && name.front() == L' ') name.erase(name.begin());
    while (!name.empty() && name.back() == L' ') name.pop_back();
    if (name.empty()) {
        bool saved = data::EditPreferences([](Json& data) { data.Set("WeatherPlace", Json()); });
        Weather::Instance().Reset();
        done(saved ? L"날씨를 사용하지 않습니다" : L"설정을 저장하지 못했습니다");
        return;
    }
    done(L"위치를 찾는 중입니다");
    auto post = window.Poster();
    background::Run("SettingsActions.FindWeatherPlace", [post, name, done] {
        std::wstring found;
        double latitude = 0, longitude = 0;
        bool known = Weather::FindPlace(name, found, latitude, longitude);
        post([known, found, latitude, longitude, done] {
            if (!known) {
                done(L"위치를 찾지 못했습니다");
                return;
            }
            bool saved = data::EditPreferences([&](Json& data) {
                data.Set("WeatherPlace", Json::Of(found));
                data.Set("WeatherLatitude", Json::Of(latitude));
                data.Set("WeatherLongitude", Json::Of(longitude));
            });
            Weather::Instance().Reset();
            done(saved ? found + L" 날씨를 표시합니다" : std::wstring(L"설정을 저장하지 못했습니다"));
        });
    });
}

}  // namespace otb
