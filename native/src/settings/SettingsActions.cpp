#include "settings/SettingsActions.h"
#include "system/SoftwareUpdate.h"

#include "shell/AdminSupport.h"
#include "shell/DesktopMenuEntry.h"
#include "shell/LogonTask.h"

#include <windows.h>

#include <thread>

#include "core/Json.h"
#include "core/Log.h"
#include "desktop/DesktopWidgets.h"
#include "dock/Dock.h"
#include "launcher/NoticePanel.h"
#include "settings/SettingsWindow.h"
#include "shell/DataStore.h"
#include "shell/Takeover.h"
#include "system/SoundFile.h"
#include "system/Weather.h"
#include "ui/Draw.h"

namespace otb {

namespace {

// Starts this program again to take over from this one, with or without the taskbar; the automatic start follows.
std::wstring Restart(bool replace) {
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return L"다시 시작하지 못했습니다";
    std::wstring quoted = L"\"" + std::wstring(path) + L"\"";
    logon::Update(replace);
    std::wstring line = quoted + (replace ? L" --replace" : L"") + L" --settings --after " + std::to_wstring(GetCurrentProcessId());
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

// WallpaperPreset.Apply: the saved desktop picture. The lock screen is not changed by the native app yet.
std::wstring ApplyWallpaper() {
    Json settings;
    data::Load(L"settings.json", settings);
    std::wstring desktop = settings["PresetDesktopWallpaper"].String(), lock = settings["PresetLockScreen"].String();
    if (desktop.empty() && lock.empty()) return L"저장한 프리셋이 없습니다";
    std::wstring result;
    if (!desktop.empty()) {
        if (GetFileAttributesW(desktop.c_str()) == INVALID_FILE_ATTRIBUTES) result += L"배경화면 파일을 찾을 수 없습니다. ";
        else if (!SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, desktop.data(), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE))
            result += L"배경화면을 바꾸지 못했습니다. ";
    }
    if (!lock.empty()) result += L"잠금화면은 네이티브 버전에서 아직 바꾸지 못합니다.";
    return result.empty() ? L"프리셋을 적용했습니다" : result;
}

std::wstring Preview(const char* fileKey) {
    Json settings;
    data::Load(L"settings.json", settings);
    std::wstring file = settings[fileKey].String();
    if (file.empty()) return L"선택한 파일 없음";
    return sound::Play(file) ? L"" : L"선택한 소리 파일을 재생하지 못했습니다. WAV 또는 MP3 파일을 선택해 주세요.";
}

}  // namespace

std::wstring SettingsAction(const SettingsApp& app, const std::string& name, int value) {
    DesktopWidgets* widgets = app.widgets ? app.widgets() : nullptr;
    if (name == "replace") return (value != 0) == app.replacing ? L"" : Restart(value != 0);
    if (name == "autohide") {
        takeover::SetAutoHide(value != 0);
        if (app.dock && app.replacing) app.dock->SetAutoHide(value != 0);
        return L"";
    }
    if (name == "icon-editor") {
        if (app.iconEditor) app.iconEditor();
        return L"";
    }
    if (name == "wallpaper-apply") return ApplyWallpaper();
    if (name == "notification-access") {
        if (app.notices) app.notices->RequestAccess();
        shell::Open(L"ms-settings:privacy-notifications");
        return L"";
    }
    if (name == "sound-notification") return Preview("NotificationSoundFile");
    if (name == "sound-charge") return Preview("ChargeSoundFile");
    if (name == "widgets-add") {
        if (!widgets) return L"바탕화면 위젯이 꺼져 있습니다";
        return widgets->OpenGallery() ? L"" : L"C# One TaskBar이 실행 중이라 저장하지 않습니다";
    }
    if (name == "widgets-arrange") return widgets && widgets->ArrangeNow() ? L"위젯을 정리했습니다" : L"바탕화면 위젯이 꺼져 있습니다";
    if (name == "widgets-default") return widgets && widgets->ResetDefault() ? L"기본 배치로 바꿨습니다" : L"바탕화면 위젯이 꺼져 있습니다";
    if (name == "fullscreen-media") {
        if (app.fullscreenMedia) app.fullscreenMedia();
        return L"";
    }
    if (name == "releases") shell::Open(L"https://github.com/Bundelldebug/OneTaskBar/releases");
    if (name == "feedback") shell::Open(update::FeedbackAddress(value).c_str());
    return L"";
}

std::wstring ChangeOutside(SettingsWindow& window, const std::string& name, bool on) {
    bool administrator = name == "admin";
    if (!administrator) data::EditPreferences([on](Json& data) { data.Set("DesktopMenuEntry", Json::Of(on)); });
    SettingsWindow* owner = &window;
    std::thread([owner, administrator, on] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::wstring message = administrator ? admin::Set(on) : menu_entry::Set(on);
        CoUninitialize();
        owner->Post([owner, message] {
            owner->Reload();
            owner->Say(message);
        });
    }).detach();
    return administrator ? L"Windows 확인을 기다립니다" : L"";
}

void CheckForUpdate(
SettingsWindow& window, bool betas, std::function<void(const std::wstring&)> done) {
    SettingsWindow* owner = &window;
    std::thread([owner, betas, done] {
        std::wstring line = update::Check(betas);
        owner->Post([line, done] { done(line); });
    }).detach();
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
    SettingsWindow* owner = &window;
    std::thread([owner, name, done] {
        std::wstring found;
        double latitude = 0, longitude = 0;
        bool known = Weather::FindPlace(name, found, latitude, longitude);
        owner->Post([known, found, latitude, longitude, done] {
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
    }).detach();
}

}  // namespace otb
