<div align="center">

<img src="assets/OneTaskBar.png" width="96" alt="One TaskBar icon">

# One TaskBar

**A dock, Start screen, quick settings and notification center in place of the Windows 11 taskbar**

C++ · Win32 · DirectX

[![Latest release](https://img.shields.io/github/v/release/Bundelldebug/OneTaskBar?label=latest)](https://github.com/Bundelldebug/OneTaskBar/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/Bundelldebug/OneTaskBar/total)](https://github.com/Bundelldebug/OneTaskBar/releases)
[![License](https://img.shields.io/github/license/Bundelldebug/OneTaskBar)](LICENSE)

[**Download stable**](https://github.com/Bundelldebug/OneTaskBar/releases/latest) · [Betas and older versions](https://github.com/Bundelldebug/OneTaskBar/releases) · [한국어](README-ko.md)

<img src="docs/images/hero.jpg" alt="Desktop with the dock, the Start screen and a live activity">

</div>

> These are captures of the running app (Fluid UI of the 10.0.2 beta, Korean language). The background, track, notifications, recent items and Wi-Fi name are sample content. Fluid UI is only offered in the beta.

## Contents

[Features](#features) · [Install](#install) · [First run](#first-run) · [Shortcuts](#shortcuts) · [Recovery](#recovery) · [Privacy and network](#privacy-and-network) · [Known limits](#known-limits) · [Build](#build)

## Features

### Dock

- Place it at the bottom, top, left or right, change its size, or hide it automatically.
- Pin apps and drag to reorder them. Running apps get a dot, and hovering shows window previews.
- Shows the notification-area icons you pinned on the Windows taskbar, with battery, Wi-Fi, volume and the clock.

### Start, all apps and search

<table>
<tr>
<td width="33%"><img src="docs/images/start.jpg" alt="Start screen"></td>
<td width="33%"><img src="docs/images/apps.jpg" alt="All apps"></td>
<td width="33%"><img src="docs/images/search.jpg" alt="Search"></td>
</tr>
<tr>
<td align="center">Pins and recent items</td>
<td align="center">All apps</td>
<td align="center">Search</td>
</tr>
</table>

- Make app folders, hide apps, or group them by your Windows Start menu folders.
- Search apps, files (through the Windows Search index) and Windows settings together, including Korean initial consonants and the wrong keyboard layout.
- The Phone Link area can be turned off.

### Quick settings

<table>
<tr>
<td width="33%"><img src="docs/images/quick-settings.jpg" alt="Quick settings"></td>
<td width="33%"><img src="docs/images/quick-toggles.jpg" alt="Unfolded toggles"></td>
<td width="33%"><img src="docs/images/quick-edit.jpg" alt="Editing the layout"></td>
</tr>
<tr>
<td align="center">At a glance</td>
<td align="center">All toggles</td>
<td align="center">Edit the layout</td>
</tr>
</table>

- Wi-Fi, Bluetooth, do not disturb, battery saver, brightness and volume.
- Pages for the sound output, per-app volume and power modes.
- Move, resize, hide and add items.

### Notification center and calendar

<img src="docs/images/notifications.jpg" width="520" alt="Notification center and calendar">

- Notifications are grouped by app, expand, and can be swiped away. New ones appear briefly at the bottom of the screen.
- Reading Windows notifications needs the [notification connection](#first-run).

### Live activities, Now Bar and Dynamic Island

<table>
<tr>
<td width="34%"><img src="docs/images/now-bar.jpg" alt="Open Now Bar"></td>
<td width="33%"><img src="docs/images/island-media.jpg" alt="Media in the island"><br><img src="docs/images/island-timer.jpg" alt="Timer in the island"></td>
<td width="33%"><img src="docs/images/fullscreen-media.jpg" alt="Fullscreen media"></td>
</tr>
<tr>
<td align="center">Now Bar</td>
<td align="center">Dynamic Island</td>
<td align="center">Fullscreen media</td>
</tr>
</table>

<img src="docs/images/live-activities.jpg" width="620" alt="Media, a screen recording and a timer side by side">

- Playing media, the Windows Clock app's timer and stopwatch, and screen recordings sit beside the dock.
- The Dynamic Island (optional, with a squircle style) shows media, notifications, volume, brightness and charging at the top of the screen.
- The fullscreen media screen can hold widgets and quick launch buttons.

### Dex style

<img src="docs/images/dex.jpg" alt="Dex style with a top status bar and a full-width taskbar">

A status bar at the top and a full-width taskbar at the bottom. Choose it under desktop style in settings.

### Desktop widgets and settings

<table>
<tr>
<td width="40%"><img src="docs/images/widget-gallery.jpg" alt="Widget gallery"></td>
<td width="60%"><img src="docs/images/settings.jpg" alt="Settings window"></td>
</tr>
<tr>
<td align="center">Widgets</td>
<td align="center">Settings</td>
</tr>
</table>

- 20 kinds of widgets: clocks, calendar, weather, to-do, player, photo, system load, network, storage, favourite apps and more. Select several to move them together, give each its own colour, and click one to open an app of your choice.
- UI 8.5, 9.0 and 9.5 (plus Fluid in the beta), light and dark modes, and touch input.
- Korean, English, Japanese and Chinese (some text may remain in Korean).
- Samsung features, such as the Galaxy Buds popup and the Samsung Settings shortcut, use the Samsung apps installed on the PC. A Samsung PC is not required for the app itself.

## Install

**Requires:** Windows 11 x64

1. Download `OneTaskBar-Setup.exe` from the [latest release](https://github.com/Bundelldebug/OneTaskBar/releases/latest) and run it.
2. It installs for the current user (`%LOCALAPPDATA%\OneTaskBar\App\Native`) without administrator rights.

> **The builds are unsigned.** Windows SmartScreen or an organization policy may warn about or block them. Do not turn off security features. You can check the files against the release's `SHA256SUMS`.

**Without installing:** extract the whole portable ZIP and run it. Windows notifications can only be connected in the installed copy.

```powershell
.\OneTaskBarNative.exe --replace
```

```powershell
.\OneTaskBarNative.exe --stop
```

**From the earlier C# version:** settings, pins and widgets carry over. The old version can be removed during setup or on the About settings page; your settings data stays.

**Uninstall:** run `Uninstall.cmd` in the install folder. If you turned on administrator-window support or the desktop menu entry, turn them off in settings first.

## First run

- **Settings:** press the home button at the top of quick settings.
- **Notifications (optional):** use the connect button in the notification center, or Settings → panels. It asks for administrator approval once.
- **Keeping Windows screens:** the Start button, Windows key, search, Alt+Tab, task view and notification center can each use the Windows version instead.

## Shortcuts

| Shortcut | Action |
| --- | --- |
| Windows key | Start |
| Win+S | Search |
| Alt+Tab | Window switcher |
| Win+Tab | Desktop overview |
| Ctrl+Shift+Tab+1 | Exit One TaskBar and restore the Windows taskbar |
| Ctrl+F / F3 (settings window) | Search settings |

Depending on your settings, the Windows key, search, Alt+Tab and task view can keep their Windows behavior.

## Recovery

- A separate guard process brings the Windows taskbar back if the app goes away.
- The emergency shortcut (Ctrl+Shift+Tab+1) can be turned off in settings. It does not work on the Windows secure desktop.

## Privacy and network

Settings, pins, search history and logs stay on this PC. There is no telemetry server. The app goes online only for:

- **Updates:** GitHub releases.
- **Weather widget:** once a location is set, approximate coordinates go to Open-Meteo (or The Weather Channel with your own key).
- **High-resolution YouTube covers (off by default):** the playing video is looked up in Samsung Browser's local history and its picture is fetched from `i.ytimg.com`.

## Known limits

- Multiple monitors, mixed display scaling and third-party pinned notification-area icons have not been checked on real devices.
- Install, update and uninstall have not been verified in every environment.
- Please report problems in [Issues](https://github.com/Bundelldebug/OneTaskBar/issues) with the app version, Windows version and steps to reproduce.

## Build

The app's source is in [`native/`](native/). It needs MinGW-w64 (`g++`, `cmake` and `ninja` from WinLibs).

```powershell
./native/Build-Native.ps1
```

The result is `native/out/OneTaskBarNative.exe`. The root `src/` folder holds the earlier C# (.NET Framework) version.

## License

[MIT](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.txt)

An independent project, not affiliated with Microsoft, Samsung or Apple. App icons and trademarks shown belong to their owners; the app reads icons from the apps installed on your PC.
