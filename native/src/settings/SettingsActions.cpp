#include "settings/SettingsActions.h"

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

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"OneTaskBarNative";

// Starts this program again to take over from this one, with or without the taskbar; the automatic start follows.
std::wstring Restart(bool replace) {
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return L"다시 시작하지 못했습니다";
    std::wstring quoted = L"\"" + std::wstring(path) + L"\"";
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        std::wstring command = quoted + (replace ? L" --replace" : L"");
        RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, REG_SZ, command.c_str(), DWORD((command.size() + 1) * sizeof(wchar_t)));
    }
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

// A new GitHub issue; nothing is sent until Submit is pressed there.
const wchar_t* const kFeedback = L"https://github.com/Bundelldebug/OneTaskBar/issues/new?title=%5B%ED%94%BC%EB%93%9C%EB%B0%B1%5D%20";

}  // namespace

std::wstring SettingsAction(const SettingsApp& app, const std::string& name, int value) {
    DesktopWidgets* widgets = app.widgets ? app.widgets() : nullptr;
    if (name == "replace") return (value != 0) == app.replacing ? L"" : Restart(value != 0);
    if (name == "autohide") {
        takeover::SetAutoHide(value != 0);
        if (app.dock && app.replacing) app.dock->SetAutoHide(value != 0);
        return L"";
    }
    if (name == "admin") return L"네이티브 버전에서는 관리자 권한 창 지원을 아직 켤 수 없습니다";
    if (name == "icon-editor") return L"네이티브 버전에는 아직 아이콘 편집기가 없습니다";
    if (name == "wallpaper-apply") return ApplyWallpaper();
    if (name == "notification-access") {
        if (app.notices) app.notices->RequestAccess();
        shell::Open(L"ms-settings:privacy-notifications");
        return L"";
    }
    if (name == "sound-notification") return Preview("NotificationSoundFile");
    if (name == "sound-charge") return Preview("ChargeSoundFile");
    if (name == "widgets-add") return L"바탕화면 위젯을 우클릭하면 추가·크기 변경·제거할 수 있습니다";
    if (name == "widgets-arrange") return widgets && widgets->ArrangeNow() ? L"위젯을 정리했습니다" : L"바탕화면 위젯이 꺼져 있습니다";
    if (name == "widgets-default") return widgets && widgets->ResetDefault() ? L"기본 배치로 바꿨습니다" : L"바탕화면 위젯이 꺼져 있습니다";
    if (name == "fullscreen-media") return L"네이티브 버전에는 아직 전체화면 미디어가 없습니다";
    if (name == "update-check") return L"네이티브 버전은 아직 업데이트를 확인하지 않습니다. 릴리스 페이지에서 확인해 주세요";
    if (name == "releases") shell::Open(L"https://github.com/Bundelldebug/OneTaskBar/releases");
    if (name == "feedback") shell::Open(kFeedback);
    return L"";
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
