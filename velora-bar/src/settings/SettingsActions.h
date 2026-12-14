#pragma once
#include <functional>
#include <string>

namespace otb {

class DesktopWidgets;
class Dock;
class NoticePanel;
class SettingsWindow;

// What the settings pages ask of the running app (settings::Host::action and ::place).
struct SettingsApp {
    SettingsWindow* window = nullptr;
    Dock* dock = nullptr;
    NoticePanel* notices = nullptr;
    std::function<DesktopWidgets*()> widgets;  // they are built again when switched
    bool replacing = false;                    // started with --replace
    std::function<void()> iconEditor;
    std::function<void()> fullscreenMedia;
};

// Starts this program again to take over from this one, with or without the taskbar. Returns a line only on failure.
std::wstring RestartApp(bool replace, const wchar_t* extra);
// "Windows 알림 연결": asks for access when the app has its identity, otherwise registers it (elevated) and restarts.
std::wstring LinkNotifications(NoticePanel* notices);
// The line the settings window shows afterwards; empty for none.
std::wstring SettingsAction(const SettingsApp& app, const std::string& name, int value);
// "날씨 위치" 적용: looks the place up on a worker and saves it, as C# WeatherService.SetPlace.
void FindWeatherPlace(SettingsWindow& window, const std::wstring& name, std::function<void(const std::wstring&)> done);

// "업데이트 확인": the GitHub check on a worker, its answer given back on the window's thread.
// "admin" and "desktop-menu": done outside the package on a worker; returns the line to show meanwhile.
std::wstring ChangeOutside(SettingsWindow& window, const std::string& name, bool on);
void CheckForUpdate(SettingsWindow& window, bool betas, std::function<void(const std::wstring&)> done);
// "업데이트 설치": downloads and verifies what the check found, then has it run outside the package.
void InstallUpdate(SettingsWindow& window, std::function<void(const std::wstring&, bool done)> report);

}  // namespace otb
