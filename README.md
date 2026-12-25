<div align="center">

<img src="assets/OneTaskBar.png" width="96" alt="One TaskBar icon">

# One TaskBar

**A dock, Start screen, quick settings and notification center in place of the Windows 11 taskbar**

C++ · Rust · Win32 · DirectX

[![Latest release](https://img.shields.io/github/v/release/Bundelldebug/OneTaskBar?label=latest)](https://github.com/Bundelldebug/OneTaskBar/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/Bundelldebug/OneTaskBar/total)](https://github.com/Bundelldebug/OneTaskBar/releases)
[![License](https://img.shields.io/github/license/Bundelldebug/OneTaskBar)](LICENSE)

[**Download stable**](https://github.com/Bundelldebug/OneTaskBar/releases/latest) · [Betas and older versions](https://github.com/Bundelldebug/OneTaskBar/releases) · [한국어](README-ko.md)

<img src="docs/images/hero.jpg" alt="Desktop with the dock, the Start screen and a live activity">

</div>

> These are captures of the running app in Fluid UI and Korean; some are from earlier versions. The background, track, notifications, recent items, Wi-Fi name, window titles and copied texts are sample content.

## Contents

[Features](#features) · [Install](#install) · [First run](#first-run) · [Shortcuts](#shortcuts) · [Recovery](#recovery) · [Privacy and network](#privacy-and-network) · [Known limits](#known-limits) · [Build](#build)

## Features

### Dock

- Place it at the bottom, top, left or right, change its size, or hide it automatically.
- Pin apps and drag to reorder them. Running apps get a dot for each window, and hovering shows window previews.
- Middle-click or Shift+click opens a new window, and the wheel over an app moves through its windows. Drop a file on an icon to open it with that app.
- Right-click an app for its recent items, app mute, side-by-side windows and end task.
- Shows the notification-area icons you pinned on the Windows taskbar, with battery, Wi-Fi, volume and the clock. CPU, memory and network readings can be added.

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
- Find an open window by its title.
- Get an answer as you type. It is worked out on the PC, without asking a server.

| Type | You get |
| --- | --- |
| `18% of 240`, `5 ft to cm` | Sums, unit conversion |
| `time in tokyo`, `100 days later` | City time, dates |
| `#1F7558` | The colour and its other codes |
| `qr https://example.com` | A QR code |
| `password 20` | A new 20-character password |
| `timer 10 min` | A countdown |
| `my ip`, `lock`, `sleep` | This PC's IP address, PC commands |

<table>
<tr>
<td width="50%"><img src="docs/images/search-answer.jpg" alt="A QR code made in the search"></td>
<td width="50%"><img src="docs/images/search-windows.jpg" alt="Open windows found by title"></td>
</tr>
<tr>
<td align="center">Answers</td>
<td align="center">Open windows</td>
</tr>
</table>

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
- Move, resize, hide and add items. Right-click a tile for its Windows settings page.

### Clipboard and stash

<table>
<tr>
<td width="50%"><img src="docs/images/clipboard.jpg" alt="Clipboard history"></td>
<td width="50%"><img src="docs/images/calendar.jpg" alt="Calendar with reminders"></td>
</tr>
<tr>
<td align="center">Clipboard history</td>
<td align="center">Calendar</td>
</tr>
</table>

- Open the clipboard history from the top of quick settings. Type to search it, then paste with the arrow keys and Enter. The last 40 texts are kept in memory only and are gone when the app closes.
- Drop files on the live activities to keep them in the stash and drag them out somewhere else later.

### Notification center and calendar

<img src="docs/images/notifications.jpg" width="520" alt="Notification center and calendar">

- Notifications are grouped by app, expand, and can be swiped away. New ones appear briefly at the bottom of the screen.
- The calendar shows public holidays (Korea), week numbers and days with reminders. Right-click a day to add one.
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
- So do answers from Claude, ChatGPT, Gemini and others, downloads and file copies, Discord calls, Steam downloads and sign-in codes. Each can be turned off.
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

- 22 kinds of widgets: clocks, calendar, weather, to-do, player, photo, system load, network, storage, favourite apps and more. Select several to move them together, give each its own colour, and click one to open an app of your choice.
- UI 8.5, 9.0, 9.5 and Fluid, light and dark modes, and touch input.
- Back up settings, pins, app folders and widgets to one file, and restore them.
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
| Win+1 to Win+0 | First to tenth app on the dock (with Shift: a new window) |
| Alt+Tab | Window switcher. Type to filter, Delete closes a window |
| Win+Tab | Desktop overview |
| Ctrl+Shift+Tab+1 | Exit One TaskBar and restore the Windows taskbar |
| Ctrl+F / F3 (settings window) | Search settings |

Depending on your settings, the Windows key, Win+number, search, Alt+Tab and task view can keep their Windows behavior.

## Recovery

- A separate guard process brings the Windows taskbar back if the app goes away.
- The emergency shortcut (Ctrl+Shift+Tab+1) can be turned off in settings. It does not work on the Windows secure desktop.

## Privacy and network

Settings, pins, search history and logs stay on this PC. There is no telemetry server. The app goes online only for:

- **Updates:** GitHub releases.
- **Weather widget:** once a location is set, approximate coordinates go to Open-Meteo (or The Weather Channel with your own key).
- **High-resolution YouTube covers (off by default):** the playing video is looked up in Samsung Browser's local history and its picture is fetched from `i.ytimg.com`.
- **Google Tasks (optional):** reminders sync with Google only after you connect it yourself.
- **Prism:** when the Prism app reports playback on another of your devices, the album cover comes from the music service's image server. This can be turned off.

## Known limits

- Multiple monitors, mixed display scaling and third-party pinned notification-area icons have not been checked on real devices.
- Shortcuts over games or apps run as administrator need administrator-window support turned on in settings.
- Install, update and uninstall have not been verified in every environment.
- Please report problems in [Issues](https://github.com/Bundelldebug/OneTaskBar/issues) with the app version, Windows version and steps to reproduce.

## Build

The app's source is in [`native/`](native/). It needs MinGW-w64 (`g++`, `cmake` and `ninja` from WinLibs) and Rust (`stable-x86_64-pc-windows-gnu`). C++ draws the interface; the logic of new features is Rust, in [`native/rust/otb_core`](native/rust/otb_core).

```powershell
rustup toolchain install stable-x86_64-pc-windows-gnu
```

```powershell
./native/Build-Native.ps1
```

The result is `native/out/OneTaskBarNative.exe`. The root `src/` folder holds the earlier C# (.NET Framework) version.

## License

[MIT](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.txt)

An independent project, not affiliated with Microsoft, Samsung or Apple. App icons and trademarks shown belong to their owners; the app reads icons from the apps installed on your PC.
