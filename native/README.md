# One TaskBar Native (C++ rewrite)

### Taskbar folders in 10.0.1 A1A1

Drop an app on another app to create a folder, or on a folder to move it there. Drop between icons to reorder. To keep the original pins, right-click an app and choose **Add to app folder**. Create a folder or select one with room for another shortcut (24 maximum). Open it to pick a single app. Click the title to rename it or use **Edit app folder** to remove shortcuts. Removing the last one unpins the folder. The folder preview uses the same renderer as Start and the app drawer.

Search can suggest a dated reminder for “Dentist tomorrow 3 pm”, “치과 내일 오후 3시 반” or
“다음 주 일요일 정오 산책”. The due date is a day. The time remains in the title and does not set an alarm.

Calendar navigation in A1F1 keeps the selection with the month, clamping to its last day.
Page Up/Down moves a month and Ctrl+Page Up/Down moves a year. Ctrl+Home/End selects the first or last
day of the month. Shift+Home/End selects Sunday or Saturday. Home still returns to today.
Ctrl+Left/Right jumps between dates with reminders loaded when the calendar opened.

The owner asked (2026-11-27) to recreate One TaskBar on Win32 with DirectX and chose a full C++ rewrite. The C# app
(`../src`) remains the behavioural reference; the native app is now used daily and reads the C# app's
data files and writes them only while the C# app is not running. Working rules: [AGENTS.md](AGENTS.md).

## Marking a pinned screenshot

Click the screenshot preview to pin it. Drag with Shift to draw, Ctrl to highlight an area,
or Ctrl+Shift to outline a rectangle. Shift+right-click undoes the last mark.
Ctrl+Shift+right-click restores it. With the picture focused, press Z to undo or Y to redo.
Use the arrow keys to move the image one pixel, or hold Shift to move ten. C centers it in the
current work area. Plus and minus zoom the image. Page Up and Page Down change opacity.
Press 1 for original size, F to fit within the current work area, or 0 to restore full opacity.
Press A for an arrow, D for a double-ended arrow, S for a straight line or O for an oval.
Use the top-row keys 3 through 8 to select red (yellow highlight), blue, green, purple, white or charcoal.
The bracket keys [ and ] adjust stroke width. T cycles highlight strength from 50% to 75%, 25% and back.
B arms a solid rectangle for one drag. The underlying source is unchanged. Key 9 resets the drawing style.
These choices affect future marks on this pin. Previous marks keep their style through undo, redo and rotation.
Drag once to draw. Escape cancels a pending tool. A normal drag then moves the pin again.
R rotates right, L rotates left, and 2 turns the picture 180 degrees. H mirrors left to right
and V flips top to bottom. The marks move with the image, including marks restored with Y.
Only the pin changes. Copy or drag it to use the transformed image.
Middle-click copies the marked image at its original resolution. Marks last until you close
the pin. A plain drag moves it, the wheel zooms, and right-click closes it.

## Clipboard image history

Turn on **Clipboard image history** in the taskbar behavior settings, then open the clipboard
from Quick Settings. Select an image to paste it. Right-click to copy it or pin it to the
screen for annotation. The pin on the card keeps it in the list when you clear other entries.

Image history starts off. It stores up to 16 MiB of losslessly packed RGB data in memory, plus thumbnails.
It accepts uncompressed 1/4/8-bit palette images, 16-bit RGB555 and RGB565 and standard 24/32-bit Windows bitmaps without accompanying text.
Images with up to 256 colours can share a palette within each entry when that saves memory.
Images are opaque. Screenshots up to 8,388,608 pixels (including 3840 × 2160) fit if their packed data fits the budget.
It skips oversized images and items excluded from history. Turning it off clears saved images,
including pinned history entries. Images already pinned to the desktop remain separate.

Use Page Up and Page Down to move through results. When search is empty, Home and End
select the first and last cards. Press F2 to pin or unpin the selected entry.

In clipboard search, type a filter before the words to find. Combine filters with spaces,
for example `:고정 :이미지 360` or `:pin :link example.com`. Start with two colons to find a literal colon.

| Filter | Matches |
| --- | --- |
| `:pin` or `:고정` | Pinned entries |
| `:image` or `:이미지` | Pictures |
| `:text` or `:텍스트` | Text entries |
| `:link` or `:링크` | Web addresses |
| `:color` or `:색상` | Hex colors |
| `:lines` or `:여러줄` | Multiline text |

## Dragging out of One TaskBar

Drag a text or picture card from clipboard history into a compatible app. You can also drag
a fresh screenshot from its corner preview. On a pinned picture, drag with the middle button
to include your marks at the original resolution. A middle click still copies it.
Image drops offer a Windows bitmap and a virtual BMP file for file managers. A drop only
copies. Esc cancels it, and One TaskBar creates no temporary file.

## Per-display taskbar settings

Under **Monitors and size**, expand the entry for the display you want to change.
Choose app labels, the clock format and seconds, the Search, Task View and Show Desktop buttons,
side margins, the gap after Start, hover magnification, running indicators, the notification
badge, charging color, Start icon, app middle-click action, wheel window switching,
wheel volume control, or when the bar should hide. The hide policy takes effect when global auto-hide is enabled.
Each option initially follows the global setting. Resetting a display removes only
its overrides. Edge and scale still apply to all displays.

## Build

MinGW-w64 (WinLibs, UCRT, g++ 16) with CMake and Ninja on PATH; no Visual Studio needed.

```powershell
./native/Build-Native.ps1          # -> native/out/OneTaskBarNative.exe (static C++ runtime, system DLLs only)
./native/Build-Native.ps1 -Clean
./native/Build-Native.ps1 -Version 9.5.15 -BuildCode A1A6 -OutputDirectory native/out/stable
./native/Build-Native.ps1 -Architecture arm64   # -> native/out/arm64/OneTaskBarNative.exe (Windows on Arm)
```

The ARM64 build is cross-compiled on an x64 PC with llvm-mingw (clang, libc++) in `../otb-toolchain/llvm-mingw-*` beside
the checkout or on PATH, and Rust's `aarch64-pc-windows-gnullvm` target
(`rustup target add aarch64-pc-windows-gnullvm --toolchain stable-x86_64-pc-windows-gnu`). An x64 PC cannot start it. To
find what clang and libc++ change, build the same source for x64 with `x86_64-w64-mingw32-clang++` and run the probes on
that; the `arm64` job of `windows-build.yml` runs the windowless checks on a real ARM64 machine. Rules that keep both
building: include what you use (libc++ brings in less), use `__uuidof` rather than id libraries, no processor
instructions outside `core/ProcessorTicks.h` and `custom/CrashLog.cpp`, and declare Windows interfaces with their real
structure types by value (x64 forgives a pointer or an integer there, ARM64 does not).
`packaging/Build-Package.ps1 -Architecture arm64` makes the ARM64 setup, zip and checksums under names of their own;
`arch.rs` picks the right setup when updating.

The native version is independent of the C# app. CMake generates both the PE resource and update metadata from the
same version. Alt+Tab activation lives in `shell/WindowActivation.*`; `-Mode activation -Timeout 120` in the native
probe runner exercises real Win32 foreground/Z-order/focus operations on owned fixture windows. If Windows denies
initial foreground setup, the orange fixture requires a physical click; the runner sends no global input.

Output device recognition is shared in `system/OutputDevices.*`; `ui/OutputIcons.*` contains original vector
silhouettes (speakers show a single unit). `-Mode output-devices` checks matching, pixels and bounded artwork reuse.
Galaxy Buds still use their installed package masks; no manufacturer's product images are bundled with these icons.

Live cards share `ui/LiveActivityView.*` and `ui/LiveAppearance.cpp`. `-Mode live-cards` exercises real own-window
topbar taps, animated card replacement, rapid source changes, same-source collapse and retirement; `clock-controls`
covers the bottom row's direct controls and original-slot collapse. Both run on isolated data without invoking a
source app. Settings fixtures resolve canonical category names rather than fixed indices.

Major 9 builds retain UI 8.5/9.0/9.5; a saved Fluid choice is kept but shown as 9.5 until a major 10 build
runs again. Build/output overrides must stay under `native/` (use ignored `native/out/` for frozen candidates).

Settings qualification: `tools/Test-SettingsRows.ps1` inventories the real settings model and checks persistence on a
data copy; its report explicitly lists deferred actions. `tools/Test-NativeProbe.ps1 -Mode options -Report ...` renders
all visible settings sections and checks actual custom blur on owned windows. `-Mode wallpaper` checks the Windows API
without changing wallpaper. These fixtures do not certify unexercised hardware/system actions. Reports must stay in
the checkout; prefer a fresh directory under `.qa-data/`. The About index is 12 when no missing-function page exists.

`tools/Test-NativeSession.ps1 -Mode Panels -Report ...` runs the full shell on a data copy, then verifies that the
installed app and guard restart with the original hash. `-Mode Recovery` checks real taskbar restoration through an
isolated guard control window (no global keys). `Test-NativeProbe.ps1 -Mode services` uses a silent WAV and a fixed
public geocoder query; `-Mode notice` waits for the full arrival before saving its two notification fixtures.

`Test-NativeSession.ps1 -Mode Runtime -Scenario Fresh` / `Used` measures the exact native main and recovery guard via
`../tools/Measure-Runtime.ps1 -Native`. Used closes the full panel workload, folds the sample-media player and enters
the production message loop before a ten-second settle and thirty-second sample. No global input or memory trimming;
the elevated helper and physical sign-in are outside this measurement.

Settings > 시작과 검색 > 시작 화면에 휴대폰 영역 표시 controls the Start phone column (`StartPhonePanel`, default on).
Turning it off opens a narrower Start menu with the same app grid and skips the phone read/image cache. The isolated
`Test-NativeProbe.ps1 -Mode start-phone` checks the default, off and on states, pictures, saved settings and pin preservation.

`Test-NativeProbe.ps1 -Mode preferences` compares cache-disabled/enabled rendering on the same visible settings
window, checks bounded layout/brush caches and release after hiding, and restores the data copy. Its helper allocation
counters and UI-thread submission timings do not represent whole-product idle CPU or memory.

Settings retain a flat category list. Related options on the right are separated into titled cards; search supports
translated labels, keywords, Korean initials and the alternate keyboard layout. The beta's Fluid UI adds its live
blur/color field, rim, chained card arrival and window fades. `-Mode options` checks navigation and actual input;
`-Mode preferences` also captures clock-driven transitions, dark/disabled states and release after closing. Stable
major 9 keeps its own appearance and does not expose Fluid.

`Test-NativeProbe.ps1 -Mode buds` keeps a notification's full picture separate from its small icon and checks both
rich popup layouts with marked source images. It also renders the actual ring/bar battery widgets with isolated
device readers and installed OEM model artwork. No notification consent or Bluetooth/charger change is requested.

`-Mode topbar-power` runs the real Dex topbar with a read-only fixture power source. It checks immediate power-message
updates, the actual one-second fallback timer, bounded in-host charging motion and stop/retirement paths, including
disabled effects, unplug and suspend. No power setting or real charger is changed; physical checks remain separate.

## Run

| Arguments | What it does |
| --- | --- |
| (none) | Island at the top centre and the dock in **preview**: floating just above the C# dock's reserved band |
| `--replace` | The dock reserves the bottom band itself (appbar), for when the C# app is stopped |
| `--no-dock` | Island only |
| `--stop` | Closes a running native instance |
| `--probe` | Island and glass self-check on the real desktop; writes `%LOCALAPPDATA%\OneTaskBar\Native\native-probe.json` |
| `--dock-probe` | Dock self-check (pins, running windows, on screen); writes `native-dock-probe.json` |
| `--glass-demo` | Holds a glass panel on screen for five seconds |
| `--panel-probe` | Opens Start and all apps by itself and saves native-panel-start.png / native-panel-drawer.png; sends no input |
| `--start-data` | Writes what Start would show (pins, recent items, phone card, icon theme) to native-start-data.txt; nothing on screen |
| `--touch-test` | Replays contacts into owned windows: tap, pan, hold-drag, cancel and actual tile reorder on isolated data; no system input injection |

Log: `%LOCALAPPDATA%\OneTaskBar\Native\native.log`.

## Layout

| Folder | Contents |
| --- | --- |
| `src/core` | `Com` (COM pointer), `Log`, `Json` (reads the C# data files) |
| `src/gfx` | `Graphics` (D3D11, Direct2D 1.1, DirectWrite, WIC), `WinComp` (Windows.UI.Composition from C++), `Surface` (no-redirection Win32 window: live blur clipped to a squircle + a Direct2D layer), `FrameClock` / `FramePacer` (frames only while something moves, paced by the compositor clock) |
| `src/ui` | `Spring`, `Motion` (SpringEase, KeySpline, Motion.Dock press), `Glyphs` (the C# Paint.Icon line icons), `Shapes` (squircle, exponent 5, same curve as the C# island), `Text` (DirectWrite formats, Segoe UI Variable / Fluent Icons) |
| `src/system` | `AudioWatcher` (Core Audio callbacks, default-device changes), `WifiWatcher` (WLAN notices, Wi-Fi generation, byte counters), `MediaSession` (Windows.Media.Control) |
| `src/shell` | `Pins` (dock pins and order), `StartData` (Start pins, app screen, catalog names, recent documents), `PhoneCompanion` (Phone Link card), `PackageLogo`, `Icons` (shell icons, prefetch, thumbnails), `AppWindows` (taskbar windows, activate/launch) |
| `src/launcher` | `LauncherPanel` (shared panel behaviour), `LauncherField`, `StartMenu`, `AppDrawer`, `SearchPanel` |
| `src/search` | `SearchText` (Korean matching), `SettingsCatalog`, `SearchData` (catalog, recommendations, history, file walk) |
| `src/island`, `src/dock` | The components |

## Things learned the hard way

- Nontrivial C++ `thread_local` values are unsafe with this statically linked MinGW emutls teardown: an installed
  crash and an actual-source reproducer reached `Retry`'s destructor after its storage was freed. Use
  `core/ThreadLocal.h` (Windows FLS) for owning per-thread containers/strings/smart pointers; keep ordinary trivial
  TLS pointers/counters. `-Mode thread-lifetime` checks independent values, resets and destruction on1024 workers.

Pinned notification icons: `system/PinnedTray*` reads the current Windows visible-area pins on one UIA worker;
`dock/PinnedTrayView*` displays them in the root Dock or Dex/TopBar. Existing `TrayIcons` still owns the hidden
overflow. Both use `TrayPixels` and contrast-aware `ui/TrayArtwork`. A1F4 adapts the popup grid to the display before scaling icons down. A status icon can change its picture
during a press. Leaving the panel cancels the press, and changes to the list cancel it as well.
A more key exposes excess pins through
`TrayPanel::TogglePinned`. `tools/Test-NativeProbe.ps1 -Mode pinned-tray` runs owned-source checks on a data copy;
it does not pin/register icons or invoke real Explorer app icons. See `docs/HANDOFF-ARCHIVE.md` for hardware limits.

Topbar redraw/cache checks: `-Mode topbar-art` verifies real logo changes,96px image bounds, unchanged redraw/charge
reuse and hide cleanup. `-Mode flight` uses an isolated fixed media target and captures its own window's fold/restore.
`-Mode launch`, `activity` and `chips` cover the owned launch scene and live activities; the runner gives clock/recording
fixtures their own files. `Test-NativeSession.ps1 -DesktopProfile Desktop|Dex` tests copied profiles in the normal loop;
its default executable is root `out/`. Use the exact executable hash and distinguish fresh, used and playing-media samples.

- MinGW's WinRT headers miss several Windows.UI.Composition interfaces; `gfx/WinComp.h` declares them. **Take IIDs and
  slot orders from the system winmd** (`[Windows.UI.Composition.Compositor,Windows.UI,ContentType=WindowsRuntime]` in
  Windows PowerShell 5.1); an IID typed from memory was wrong.
- The host backdrop brush blurs only when it is a visual's own brush; inside a mask brush it shows the backdrop
  unblurred. Shape the glass with a geometric clip from a Direct2D path instead.
- `DwmFlush` returns at once when nothing is pending, which made the animation loop spin a core; pace on
  `DCompositionWaitForCompositorClock`.
- **A range-for over `Json::ReadFile(...).Items()` reads freed memory**: the temporary document dies before the loop body. Keep the document in a variable first.
- Build-Native.ps1 copies into `out/`; stop a running native app before building or the copy fails.
- Release every COM object before `RoUninitialize` (static caches included) or the process faults on exit.
- **Never declare a Windows-implemented COM/WinRT interface in an anonymous namespace.** GCC sees an abstract class
  with internal linkage and no implementation in the file, decides no such object exists, and turns calls through it
  into jumps to nowhere in optimised builds only (the media session crashed in Release, ran in Debug).
- Parameterized WinRT IIDs (`IAsyncOperation<T>`, `TypedEventHandler<A,B>`) come from `tools/PinterfaceIid.ps1`, which
  reproduces known values (`IVector<String>`, `IReference<Int32>`).
- In MinGW `boolean` and `BYTE` are both `unsigned char`; `windows.foundation.h` then defines `IReference<unsigned char>`
  twice. CMake defines the boolean copy's include guard.

## Status

Done: devices, glass, frame pacing, island (idle pill, volume and charge feedback, media pill and card with
previous / play-pause / next through `system/MediaSession`), dock preview matching the C# dock's sizes, glass, glyphs, battery capsule, clock and button motion (start piece,
search button, pins in the C# order, divider and unpinned running apps, running dots, launch / bring forward / minimise /
cycle, double-launch guard, Wi-Fi, volume, battery, show desktop, clock with seconds). Media was verified only with no session playing (manager connects, state "none"); a playing
track, its cover and the card controls have not been seen on screen yet. Not yet: island notifications, tray, Start, search, all-apps, quick settings, notification centre, Now Bar,
banners, Dex top bar, widgets, settings, accessibility (UI Automation), drag to reorder, multi-monitor, appbar edge
choice. See `docs/HANDOFF.md` for the latest state.

## Reference UI and artwork checks (A1A5)
UI95+ Quick and fullscreen media follow the owner's reference proportions; native dock/DexLayout.h owns DeX metrics. Optional4x2 Daily briefing reads local date/configured weather and is available in the widget gallery; existing saved layouts remain. MediaLogo.cpp requests physical raster size after all transforms. MediaArtwork.cpp owns player image/tint/shape caches by source and canonical device and retires them on actual hide; FullscreenBackdrop.cpp caches diffuse wallpaper per opening. -Mode reference-ui, dex, media-logo, media-art and render-quality provide owned screenshots and resource/geometry checks. The render-quality report records actual hard/soft corner coverage across four scales; it does not replace a physical monitor transfer. Packaging can reuse an explicitly hash-verified executable with -Executable/-ExpectedSha256 so measured bytes are shipped unchanged.

Since 10.0.1 A1A2: the live activity style "삼성 헤드라인" gives the bottom bar the black capsules of the squircle island. On the fullscreen screen, what is running stands behind the media as cards: swipe or drag the bottom capsule or the open player to go through them, press the capsule to open it, and drag a widget to move it without entering edit mode first. An app or folder dragged from Start or all apps onto the dock is pinned there as a copy.
