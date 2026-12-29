# Native (C++) app: working rules

Read the root `AGENTS.md` and the first section of `docs/HANDOFF.md` first (newest on top). This file holds the rules that apply to
`native/`, the C++ Win32 + DirectX rewrite of the C# app in `src/`. The goal is the same look, animation and behaviour
as the C# app. `docs/NATIVE_PARITY.md` is the checklist; `native/README.md` describes the layout and the lessons
learned (read "Things learned the hard way" before touching COM or WinRT code).

## The owner's wishes

- Reply in Korean. Say what a long command is about to do before starting it.
- The port is done; new work comes from the owner or, when they ask for more, from `docs/COMPETITION.md`. Commit each finished stage.
- New features go into Rust (`rust/otb_core`, bridge `src/core/RustFeatures.h`); C++ draws in the existing look and forwards input.
- Do not change the look (glass, colours, shapes) without showing a real screenshot and getting an OK. No lower frame rates to save processor time.
- Stable releases only, no betas or prereleases. After each version: a detailed report in Korean with screenshots.
- Apply each finished item to this PC (it runs the native app), and report the installed hash.
- Debug with real runs: take screenshots or recordings and look at the frames before calling something done.
- When a reference video or description says where an animation starts or how it moves, take it literally.
- Settings the native app does not act on sit on the "미구현 기능" page: `rows.back().missing = true;` in
  `src/settings/SettingsPages.cpp`. When a feature lands, remove the mark so the row returns to its C# place.
- Before publishing a release: measure idle CPU and memory, fix, re-measure. Do not push or publish unless asked.

## Safety limits

- This PC is in daily use with the native app in replace mode. After any test that stops it, make sure it is running
  again (`Get-Process OneTaskBarNative` shows two: the app and its guard). A test build started without a test flag
  says "already running" and exits.
- Do not script mouse or keyboard input. Use the built-in test modes, screenshots, or messages posted only to the
  app's own windows.
- Test data writes on a copy of the data folder (`ONETASKBAR_DATA_FOLDER`), never on the live files. The native app
  writes the C# data files only while the C# `OneTaskBar.exe` is not running.
- Do not approve UAC prompts and do not change the notification registration unless asked.
- The packaged app's registry writes are private to its package. Do not work around that by writing the registry or
  other persistence from outside the package yourself; tell the owner instead. The app's own switches for the desktop
  menu entry and administrator window support do it only when the owner turns them: do not turn them on, run the
  `--desktop-menu` / `--admin-*` modes or approve the UAC prompt.

## Build, apply, check

```powershell
./native/Build-Native.ps1                                   # -> native/out/OneTaskBarNative.exe
./native/Build-Native.ps1 -Architecture arm64               # -> native/out/arm64/OneTaskBarNative.exe (Windows on Arm; cannot start on this PC)
./native/tools/Apply-Native.ps1                             # stop, copy to %LOCALAPPDATA%\OneTaskBar\App\Native, restart, print hash
./native/tools/Test-Panels.ps1 -Data .qa-data/native-data   # --panel-probe on a data copy, then restarts the installed app
./native/tools/Shot-Settings.ps1 -Data .qa-data/native-data -Out .qa-data/page.png -Page 12
```

- `Apply-VerifiedNative.ps1` also backs up the installed exe, checks app + guard and the hash, and rolls back on failure.
  `Test-Fullscreen.ps1` and `Test-DockEdges.ps1` check those areas.
- `Test-All.ps1 -Report .qa-data/<new>` runs every isolated check and the sessions on one frozen exe (about 25 minutes); one mode: `Test-NativeProbe.ps1 -Mode features -UIVersion 95 -Executable native/out/OneTaskBarNative.exe -Report .qa-data/<new>`. Do not build or run another check that shows windows meanwhile.
- `Measure-Work.ps1 -Report .qa-data/<new> [-Music]`: processor by cycles, private memory and what the time goes to.
- The compiler and Rust's GNU toolchain are at `F:/AI/otb-toolchain/mingw64/bin` (`Build-Native.ps1` finds it). `cargo +stable-x86_64-pc-windows-gnu test --offline --release` in `rust/otb_core` runs the Rust tests.
- Every release has both x64 and ARM64: `packaging/Build-Package.ps1` once per `-Architecture`, all six files in one GitHub release.
  The ARM64 compiler is `F:/AI/otb-toolchain/llvm-mingw-*`; what to mind in the code is in `README.md`, Build.
- From bash, unset `PSModulePath` before starting Windows PowerShell 5.1, or its own cmdlets are missing.
- The build code (A1D4) stands in `Build-Native.ps1`, `CMakeLists.txt`, `packaging/Build-Package.ps1` and `.github/workflows/windows-build.yml`.
- Make the data copy from the `*.json` files in `%LOCALAPPDATA%\OneTaskBar\Data`, under the ignored `.qa-data/`.
- Own-window checks that send no input (run the built exe with the flag): `--band-test`, `--island-test`,
  `--fullscreen-test`, `--drop-test`, `--flight-test` (record it with ffmpeg gdigrab), `--nowbar-ink-test`, `--loc-test` (translations and dates as text, no window). `--data-test` covers the data writes on a copy.
- Screenshots (`native-panel-*.png`) and `native.log` are in `%LOCALAPPDATA%\OneTaskBar\Native`. Look at file times:
  a probe run may skip shots and leave old pictures behind.
- Settings are nested: seven roots, then visible child pages owned by the relevant root. `--options-test` exercises the
  search, back navigation and the leaf controls on isolated data. `Shot-Settings.ps1` defaults to General (page 0).
  Do not hard-code another numeric page in fixtures: resolve names via `SettingsWindow::SectionIndex`. Fluid pages
  remain unavailable below UI 10 and in stable builds.
- Both coding apps are packaged, so a write to `%LOCALAPPDATA%` from your sandbox may land in a private copy that the
  owner's app never sees. After applying, check that the running process is the installed exe with the expected hash;
  if it is not, ask the owner to run `Apply-Native.ps1` from a normal PowerShell.

## Code and tool pitfalls

- Files mix LF and CRLF: keep each file's own line endings. In scripted edits, check that the replacement matched.
- Heredocs and `perl -e` easily halve backslashes (`L"\\settings.json"` became `\s`, `\\n...` became a newline).
- `FrameClock::Tick` copies the step list, so a `mutable` lambda loses its state every frame: keep it in members.
- `FrameClock` needs one key per animation; `Running(key)` tells whether it is still going.
- Pixel loops that skip ahead must move forward for fractional bounds (a refraction skip looped forever).
- A surface with its own dark backing (Now Bar, cover-toned cards) takes light ink in every mode; `material::Text()` turns
  dark in the Fluid light mode.
- New Korean UI wording needs an entry in `src/ui/LocNative.cpp` unless the C# tables have it (`ui/LocTables.cpp` is
  generated by `tools/Make-LocTables.pl`). Format dates with `loc::Date`.

## Quick Settings icon identity
The One TaskBar settings action (QuickPanel kHome) keeps its house glyph in every UI version. This is the owner's explicit preference (2026-12-02); keep it distinct from the separate Samsung settings shortcut.

Quick Settings' clock/date presentation follows the notification panel's header (owner,2026-12-02): same time/date format, font sizes and stacked arrangement. Keep the house action while changing the clock.
