# Focused debugging

Use this routing table before reading source. The probe runner prints one result per fixture, then the location of a compact `summary.json`. Open the failing fixture's report for the assertion and its own PNGs. Reports may include several checks; a successful fixture does not prove behavior on hardware that was absent.

```powershell
./Build.ps1 -SkipTests
./tools/Test-UI.ps1 -List
./tools/Test-UI.ps1 -Area Quick
# One specific isolated fixture:
./tools/Test-UI.ps1 -Probe 'popup-probe'
# Release regression suite, also used by CI:
./tools/Test-UI.ps1 -Area All
```

| Symptom | Read first | Fixture area / useful report |
| --- | --- | --- |
| Squircle outline, native artwork, per-app override, export or icon toggle | `SquircleGeometry.cs` shares the Samsung-style outline with brand assets; `AppIconShape.cs` masks native images; `AppIconTheme.cs` has a bounded frozen-image cache. `AppIconFiles.cs` owns overrides/export, `AppIconStudio.cs` owns the editor. Never replace app artwork with drawn logos. `AppIcons.DeferredIcon` refreshes visible presenters on `AppIconTheme.Changed`, without device rescans. | Launcher / `squircle-icon-probe`; optional `--live-icons` compares installed app sources |
| New widget appears below a gap | `QuickWidgetLayout.PlaceFirst` in `QuickWidgetModel.cs`, `QuickGridSurface.ExtractAction` in `QuickGridEditing.cs` | Quick / `quick9-probe` |
| Toggle group order, extraction, adding or resizing | `QuickGridEditing.cs`, `QuickToggleOrder.cs`, `QuickWidgetBoard.cs` | Quick |
| Wrong connected state or unchanged control flicker | `QuickGridState.cs`, `QuickToggleButton.cs`, `BudsConnection.cs` | Quick; Dock / `desktop-behavior-probe` |
| Wrong icon/name in picker | `QuickWidgetPicker.cs`, `QuickSettingCatalog.cs`, `QuickSettingIcons.cs` | Quick |
| Rounded output corner, selected output, cover tint | `AudioOutputView.cs`, `DetailWindow.cs` sound case, `ArtworkPalette.OutputSurface` | Notifications / `popup-probe` |
| Keyboard volume/brightness bar disappears or mismatches Quick Settings | `HudWindow` in `Windows.cs`, `PillSlider.UnfilledBrush` in `PillSliderGlass.cs`, `GlassWindow` in `Controls.cs`, `NativeOsdGate.cs` | Glass; Settings / `panel-theme-probe` |
| Media wave, title, responsive layout or low-res art | `MediaPlayerModern.cs`, `MediaWave.cs`, `MarqueeTitle.cs`, `YouTubeArtwork.cs` | Media |
| Fullscreen or pill motion is jerky, jumps, or does not bend when reversed | `SpringMotion.cs` (critically damped `SpringValue`, shared `Handoff`); `FullscreenMedia.Layout` sets spring targets and `ApplyMotion` draws them; `NowBar.Retarget`, `DynamicIsland.MoveTo` | Media / `fullscreen-media-probe` (frame-by-frame cover trace) |
| A timed animation (fade, hover, pop-in, panel open) feels stiff or does not settle softly | `SpringEase.cs` is the one curve (damped spring from rest; `Smooth` no overshoot, `Snappy`, `Bouncy`). `Motion.Tween`/`PanelTween`/`Launcher`, `ToggleSwitch`, and the hand-driven frame loops (`TransientGlass`, `NotificationBanners`, `Windows` reveal/resize, `WindowPlacement`) all call it; do not add new cubic or spline eases | Glass / `glass95-probe` |
| Liquid glass (optional, off by default) looks flat, black, or leaves the standard material on | `LiquidGlass.cs` (radius, saturation lift, thin tint); `CompositionBlur.CreateVivid` chains blur then saturation; `LiveBackdrop.SetBlurRadius(radius,saturation)` updates the running effect; `GlassWindow.ApplyMaterial` picks it per surface. Blur off or UI below 9.5 always wins | Glass / `glass95-probe` |
| App window enters or leaves the media pill with the wrong feel | `MediaFlightTiming.cs` (spring position, 380/420 ms), `MediaFlightPose.cs` (tilt up to 26° largest near the pill, defocus), `MediaWindowPlane.cs`; the reference was two phone recordings of the same gesture | Media / `media9-probe`, `fullscreen-media-probe` |
| Expanded fullscreen player layout (track on the cover, no panel) | `FullscreenCaption.cs` draws title and artist over the cover; `MediaPlayerFullscreen.cs` `FitFullscreenExpandedControls` and the expanded branch of `ApplyFullscreenLayout`; the card fill fades through `fill` in `FullscreenMedia.cs` | Media / `fullscreen-media-probe` |
| Liquid glass edge look | `GlassTile.cs` `GlassOptics.LiquidEdge` (soft edge glow and glint, panels via `GlassLens.cs`); true displacement is not available because Windows composition rejects the DisplacementMap effect (`ArgumentException` when the effect is created). `--liquid-diag` with an isolated `ONE_TASKBAR_DATA` captures the panel over a striped scene | Glass / `glass95-probe` |
| Tray icon edges are stair-stepped | `TrayIconSmoother.cs` redraws sub-96 px icons on a 192 px grid (bicubic, then a steepened alpha edge); `--tray-smooth-diag` writes a comparison | Dock / `tray-overflow-probe` |
| Dock is missing from ShareX, Snipping Tool or other capture output | The tool's screen-sized selection layer counted as a fullscreen app and hid the dock. FullscreenVisibility.IsCaptureTool and CaptureToolProcess skip those processes; add a name to captureTools for another tool. Plain GDI BitBlt captures the dock correctly, so this is about hiding, not capture flags | Dock / desktop-behavior-probe |
| Hidden-icons panel size or clipped side-dock clock | `TrayPanelSizing.cs` controls the popup. `DockGeometry.ConfigureEdge` and `SideStatusLength` share fixed row heights; the clock row follows `DockClock.SideHeight`. | Dock / `tray-overflow-probe`, Settings / `beta-feedback-probe` (`side-status-*.png`) |
| Auto-hide dock does not come up with the Windows key or search | `Shell.RevealAutoHideDock` is called from `ToggleStart` and `ToggleSearch`; it calls `DockHost.Reveal`, and the dock hides again through `UpdateVisibility` once no panel is open | Dock / `desktop-behavior-probe` |
| Dynamic Island size or the reserved top band | `DynamicIslandLayout` constants (`IdleWidth`, `MediaWidth`, `CompactHeight`) and `IslandSafeArea.Height`; idle and media share one height so playing never grows it downward. The probe needs the installed app stopped, because the real island holds the top work area | Media / `dynamic-island-probe` |
| Top status bar, charging capsule or maximized-window band | `TopStatusBar.cs` caches unchanged labels and art; `TopBarCharge.cs` overlays charging without resizing the status host. `DynamicIslandController.cs` retains `SafeAreaCurtain.cs`; `TopBarBand.cs` samples a thin strip inside the adjacent maximized window, off the UI thread, at most every two seconds. | Dock / `topbar-probe`; `--topbar-runtime-probe` provides an isolated idle topbar/dock measurement without desktop hooks or hardware writes |
| Squircle island shape, tile, rim or the small left island | `Preferences.SquircleIsland`, `IslandSquircleShape.cs` (corner superellipse), `DynamicIslandSquircle.cs` (`SetSquircle`, `DressSquircle`, `ShowSatellite`, `PlaceSquircleShape`); sizes in `DynamicIslandLayout.MediaPillWidth` | Media / `squircle-island-probe` (writes pill, open, split and card PNGs) |
| Media window flight lands on the wrong capsule | `Preferences.MediaFlightToIsland`, `ShellController.MediaMotionIsland`, `DynamicIsland.MediaCapsule` | Media / `media9-probe` |
| A low-end PC feels slow | `Performance.cs` (`Light`: automatic for weak PCs or forced by the setting) gates pointer glass light, liquid glass, flight defocus and the wave and marquee step; live-state.json records `tickAvgMs`, `tickMaxMs` and the slowest `tickSections` of the shell pass | Resources |
| Widgets sit under a side dock | `DesktopWidgets.Work` reads the live work area; a cached `Screen.WorkingArea` stays stale when the dock reserves another edge | Dock / `desktop-widgets-probe` |
| Start user name, pinned tile alignment, web search | `AccountName.cs` (Microsoft display name), `StartWindow.cs` fixed-height pin tiles, `SearchWindow.WebCard` and `LauncherSearch.OpenWeb` (default browser through ShellExecute) | Launcher / `launcher-keyboard-probe` |
| Steam pin turns generic or opens Documents after its window closes (#25) | `SteamLauncher.cs` repairs client metadata from the installed Steam entry, shortcut or bounded helper ancestors. Client launch goes to `steam.exe`, never the Chromium helper or a window-only AppsFolder ID. Game AppIDs remain separate. | `self-test` / `AppMetadataChecks.CheckSteam` |
| Collapsed-media tiles cannot be moved, resized or added | `FullscreenTileEditing.cs` (right-click or long press, ring and badge overlay, bar, chooser); order lives in `FullscreenTiles`, hidden tiles keep their slot through `Merged` | Media / `fullscreen-tiles-probe` |
| Blank blurred shape on screen, or Windows' own volume/brightness bar shows | `LiveBackdrop.SweepOrphans` (blur left behind a hidden or cloaked window), `NativeOsdGate.Hold` (cover is kept 60 s through brief audio or brightness loss) | Glass / `glass95-probe` |
| Fullscreen media, artwork size switch or separate PC lock | `FullscreenMedia.cs`, `FullscreenMediaController.cs`; artwork resizing belongs only to this fullscreen surface. Its clock uses `h:mm` without AM/PM. | `fullscreen-media-probe` also verifies ordinary player artwork opens the app |
| Tray icons look jagged or soft | `TrayIconPixels.RemoveBackground` (soft edge, not a hard cut), `TrayIcons.Open` (prefers the shell's large program picture when it matches), `TrayIconVisual.Snap` (whole-pixel placement) | Dock / `tray-overflow-probe` |
| Outline where a restoring media window will appear | `MediaWindowPlane.CoverRestoringWindow` covers the window plus its shadow margin, inside the work area. `--media-foreign-diag` opens Character Map, runs the restore flight and saves screenshots (manual, not a fixture) | Media / `nowbar9-probe` |
| Media minimize/restore overlap, tilt or interrupted handoff | `MediaWindowMotion.cs` starts bounded focus/hover capture without a timer or shared worker queue. A minimize/restore generation invalidates late captures even after the source reappears. `MediaFlightTiming.cs` and `MediaFlightPose.cs` share the path with `NowBarFlight.cs`. `MediaWindowPlane.cs` batches mesh changes and keeps the texture frozen. Hidden prepared planes own no backdrop; foreign restores reuse a cached desktop cover. | `fullscreen-media-probe`, `nowbar9-probe`; `MediaFlightChecks` covers capture races and extent/endpoint continuity. `media-flight-timing.json` exists only in fixture mode; production does not attach dispatcher tracing. `media-window-lease.json` contains handles/state only. |
| Panel icon/text color differs from the selected theme | `Glass95.cs`, `PanelMaterial.cs`, `AppTheme.cs`. Colors follow the selected panel theme; background sampling and adaptive color timers have been removed. `DeviceSymbol` must never freeze a borrowed brush. | `panel-theme-probe`, `glass95-probe` |
| Desktop or collapsed-media tile looks wrong | `InfoTiles.cs` owns the catalog and tokens such as `clock-digital:2x1`; `InfoTileClocks.cs`, `InfoTileDevices.cs` and `InfoTileActions.cs` render them. `TileScheme.cs` picks plain card colors or wallpaper ink. `FullscreenWidgets.cs` places the collapsed strip and corner apps. | `fullscreen-tiles-probe` saves one PNG per tile size |
| Desktop widget ignores clicks or opacity/blur looks wrong | ``DesktopWidgetNative.IconsOnTop`` / ``ChildAt``: a widget under the transparent ``SysListView32`` is visible but gets no input. ``WidgetMaterial.cs`` renders the blur from the wallpaper; child windows have no DWM backdrop. ``DesktopWidgetView.Press/Release`` split click, long press and control clicks. | ``--desktop-widgets-live`` asserts ``receivesClicks`` and runs the edit scenario on the real desktop |
| Desktop widget placement or icon overlap | `DesktopWidgets.cs` moves and settles; `DesktopWidgetStore.FindFree` picks the nearest free grid position; `DesktopIcons.cs` reads icon rectangles through UI Automation only. | `desktop-widgets-probe`; `--desktop-widgets-live` checks the real desktop and reports the icon count |
| Dock or Start background customization | `SettingsMaterials.cs`, `SurfaceMaterial.cs`, `CompositionBlur.cs`. `Preferences.AppearanceChanged` updates only these surfaces; it must not rebuild the shell or refresh devices. Blur zero disables the backdrop, and reset restores the selected UI material. | `surface-material-probe` |
| Fullscreen media artwork, wallpaper or controller differs from other players | `FullscreenMedia.cs` hosts the shared `MediaPlayerView`; `MediaPlayerFullscreen.cs` switches its full controls to a compact pill and reserves the single artwork slot. `MediaWave.WaveDecoration` draws the pill's bottom wave without seek polling. Card and artwork share one morph callback; timeline refreshes must not restart it. `DesktopWallpaper.cs` loads the monitor wallpaper off the UI thread; hidden screens release it. | `fullscreen-media-probe`, `media9-probe`, `nowbar9-probe` |
| YouTube absent or a paused app masks playing media | `MediaSessionCatalog.cs` observes playback changes across providers; `MediaSessionPolicy` prefers playing over paused sessions. `SystemServices` clears previous-provider metadata on switch. | `self-test`; `--media-sessions-probe` reads app IDs/status only. An absent browser provider cannot be selected; verify the actual player state before changing app code. |
| Install fails when Windows known folders are empty | `Resolve-UserFolder` in `Install.ps1`; Documents/Desktop are optional, LocalAppData has profile/environment fallbacks | `tools/Test-InstallFolders.ps1` |
| Different floating popup and quick-panel tint | `PanelMaterial.PopupSurface`, `WindowPreview.ApplyMaterial`, `WindowSwitcherView.cs` | Dock; Notifications; Settings / `panel-theme-probe` |
| Dock missing on desktop or wrong fullscreen monitor | `DockHost.UpdateVisibility` / `Reveal` in `Windows.cs`, `Native.EnsureDockVisible`, `FullscreenVisibility.cs`. The fullscreen media surface registers its HWND until close; ordinary owned panels stay excluded. Edge entry rechecks current fullscreen geometry before revealing. | Dock / `desktop-behavior-probe`; `FullscreenDockChecks` covers the edge-event/timer race and recovery after hiding media |
| Browser fullscreen leaves dock visible with maximized-behind-dock enabled (#20) | `FullscreenVisibility.IsFullscreen`: Chromium can keep `WS_MAXIMIZE` in fullscreen. A captionless browser client covering all four monitor edges is fullscreen; a normal captioned maximized browser is not. Capture/native-pass filters remain in place. | Dock / `desktop-behavior-probe`; real Edge CDP maximize/fullscreen/maximize evidence under `.qa-data/browser-fullscreen-20261111/` |
| Repeated white framed “Hidden Window” windows at boot (#24) | `Native.EnsureDockVisible` must show only the registered backdrop and dock HWND. `ShowInTaskbar=false` can create an invisible WPF owner: never show an arbitrary `GW_OWNER`. | Dock / `desktop-behavior-probe`; `DockShellChecks.CheckHiddenOwners` repeats recovery with blur on, off, and unavailable |
| Compact weather/clock tile sizes or calendar day colors (#23) | `InfoTiles.cs` lists saved size tokens; `InfoTileClocks.cs` marks weekends and caches `CalendarHolidays.cs` per year. Korean holidays are region-gated; unannounced one-off holidays are not inferred. | Media / `fullscreen-tiles-probe` |
| Light dock looks solid or background-free controls lack contrast | explicit dock branch in `GlassWindow.ApplyMaterial`, `DockAppearance.Glass` / `Readability`, `Glass95.DockInk` | Dock / `desktop-behavior-probe` includes `DockMaterialChecks` |
| Virtual display leaves the dock hidden after the last app closes | `FullscreenVisibility.PassiveSurface`, `DockHost.UpdateVisibility` desktop-idle recovery | Dock / `desktop-behavior-probe` |
| Top capsule, fullscreen/title-bar overlap, notification or status expiry | `DynamicIslandController.cs`, `DynamicIslandState.cs`, `DynamicIsland.cs`, `IslandNotificationView.cs`, `IslandSafeArea.cs` | Media / `dynamic-island-probe`; `live-state.json` records visibility/motion only |
| Desktop overview stutters or leaves a black preview window | `DesktopOverviewController.cs`, `DesktopOverview.cs`, `SwitchThumbnail` in `WindowSwitcherView.cs` | Dock / `desktop-overview-probe`; `desktop-overview-timing.json` contains counts/timing only |
| Tray icons, native-host fallback or recovery | `TrayOverflowController.cs` selects native/custom. `TrayOpenMask.cs` masks the source before opening; `TrayFrame.cs` reads its own rendered pixels. `TrayIconRefresh.cs` / `TrayIconPixels.cs` update changed status icons only while the popup is open. `TrayIconQuality.cs` retains an original image only when its shape and status colors match the live icon; `TrayIconVisual.cs` handles fixed theme ink and dark-logo backing. `TrayOverflowWindow.cs` owns the timer/session. | Dock / `tray-overflow-probe`; `TrayFrameChecks` changes an owned source icon while masked; `TrayIconQualityChecks` covers resolution, status colors/badges and contrast. `tray-proxy-state.json` and `tray-live-icons` contain counts only. No Explorer notification callback replacement. |
| Glass rim or backdrop clipping | `GlassTile.cs` (`GlassOptics`), `LiveBackdrop.Resize` | Glass / `glass95-probe` |
| Alt+Tab does not raise an existing active app, especially Samsung Notes | `SwitchSession` in `WindowSwitchModel.cs` normalizes foreground children; `WindowActivationDiagnostics.ResponseTarget` probes the host frame, `WindowActivationFocus.cs` targets actual content; a denied optional destination queue must not abort activation | Dock / `window-switcher-probe`, `window-activation-probe`; private `window-activation-last.json` records classes/handles and queue errors, never titles/content |
| Search order, recent chips or keyboard focus | `SearchWindow.cs`, `SearchNavigation.cs`, `LauncherInputChecks.cs` | Launcher |
| Settings blank, search empty strips, version label | `SettingsWindow.cs`, `SettingsPages.cs`, `UIVersionPicker.cs` | Settings |
| Display selection, disconnected monitor or wrong dock count | `DockDisplays.cs`, `ShellController.Relayout` | `self-test` checks saved device selection, primary-following and disconnect fallback; use real secondary hardware to verify its placement |
| Status touch keyboard / Cast button does not open | `DockStatusItems.cs`, `TouchKeyboard.cs`, `SystemPanels.Cast` | `quick9-probe` checks distinct symbols and placement; real system-panel invocation is a separate manual check |
| Dock zoom, compact clock, scaled click/popup placement | `DockSizing.cs`, `DockClock.cs`, `DockGeometry.cs`, `NowBarLayout.cs` | Settings / `beta-feedback-probe`, `DockSizingChecks`; Dock / `tray-overflow-probe` preserves real DPI while scaling anchor gaps |
| Linked panel color or settings transition residue | `PanelTint.cs`, `SettingsPageMotion.cs` | `panel-theme-probe`, `settings-visibility-probe` |
| Notification logo, image, action or stale cache | `NotificationService.cs`, `NotificationIcons.cs`, `NativeToastAssets.cs` | Notifications; `self-test` includes asset/cache checks |
| Notification connection fails after install/move or testing another copy | `NotificationIdentity.Find/RegisterHelper`, `NotificationRegistration.ForLocation` | `self-test` covers revision planning, path matching and preserved identity/capability. Check the current user's package `EffectiveExternalPath` against the installed executable; desktop reviews must use the installed copy. Never delete registration or change security policy to repair a path. |
| Notification swipe opens instead of deleting, or fails to settle | `NotificationSwipe.cs`, `NotificationStack.cs` | Notifications / `notification-swipe-probe`, `notification-stack-probe`; add `--inspect --review-ui` for a disposable mouse fixture |
| Custom notification sound or repeated sounds | `NotificationAudio.cs`, `SettingsSound.cs`, `NotificationBanners.Show` | `self-test` checks disabled defaults and independent persistence; live sounds require a fresh eligible banner, not a history refresh |
| Login delay, idle resource growth | `Startup.cs`, `Shell.cs`, `RuntimeCadence.cs`, `MemoryChecks.cs` | Startup; Resources |
| Portable move breaks logon startup (#12) | `LogonStartup.RegisterOwnedTask` updates an existing task only after `LogonTaskIdentity` validates its source marker, current user, single logon trigger/action and least privilege. Task Scheduler may normalize trigger SID to account name. No automatic redirection between copies. | Startup / `self-test`; `--startup-registration-probe` creates, relocates and removes a disabled temporary task; never runs it or changes the real startup task. |
| NowBar wave or title scroll steps, or differs between PCs | `MediaWave.cs` follows display rendering. `MarqueeTitle.cs` accumulates display time toward a 60 Hz update and ignores duplicate render events, avoiding alternate-frame stalls at 75 Hz. The title is drawn once; scrolling moves its transform. | Media / `fullscreen-tiles-probe` (observed title update rate), `nowbar-probe` |
| Software information, update check or install | `WelcomeAbout.cs` (settings page after Recovery), `SoftwareUpdate.cs`. It contacts GitHub only when the button is pressed: latest stable release, then `OneTaskBar-Setup.exe` is downloaded to a private temp folder, its size and SHA-256 are checked against the release asset digest, and `Setup --quiet` replaces and restarts the app. A release without a digest is refused. | Settings / `settings-visibility-probe`; the live check needs network access |
| Fluid UI (10.0 beta) look, or the version label with a letter | `Fluid.cs` (`Fluid.Enabled` = UI version 100 on the glass build), `DynamicIslandFluid.cs` (island material, light, orb, elastic spring through `SpringValue.Damping`), `LiquidGlass.Enabled/Tint` and `Glass95.Edge/Rim` (warm tint and rim, liquid material forced on), `UIVersionPicker.cs`/`UIVersionPreview.cs` (picker entry and BETA tag). The settings and About version text comes from `SoftwareUpdate.CurrentText`, which adds the letter from the product version (`9.5.13b`); `IsNewer` ranks a later letter as newer. | Media / `fluid-island-probe` (writes island and preview PNGs), Glass / `glass95-probe` |
| Windows 10 tray fails to open (#11) | `TrayLegacyButton` handles classic `ToolbarWindow32` through MSAA when UIA supplies no actionable buttons, and the classic chevron when UIA invocation is unavailable. Re-read current tooltip/bounds, verify the visible name before invoking, and retain an already-open native fallback instead of toggling it. | Dock / `tray-overflow-probe`; `TrayLegacyChecks` uses an owned classic toolbar, reads it on the loader thread, activates it once and rejects stale targets. Windows 10 shell hardware still needs separate verification. |

## Runtime measurements

Native touch/drag: start at `native/src/ui/TouchInput.*`, then `gfx/Surface.cpp`, `launcher/LauncherPanel.cpp` and
`launcher/TileDrag.cpp` / `dock/DockDrag.cpp`. Raw desktop widget windows bind the same router in `DesktopWidgets.cpp`.
Use `Test-NativeProbe.ps1 -Mode touch`; settings touch controls are also in `-Mode options`. Packet replay is not
physical-digitizer verification. Input handlers must use the active contact position/button, not just the mouse cursor.

Native Start phone panel: `StartMenu::Load` caches `StartPhonePanel`, `Preferred` removes the column width and
`Content` skips the phone when off. `StartMenuChecks.cpp` / `Test-NativeProbe.ps1 -Mode start-phone` checks the actual
panel and image lifetime. Keep the absent-key default on; never parse the preference again on every paint.

Native settings paint: `settings/SettingsCache.*` owns bounded DirectWrite layouts and Direct2D brushes for one window.
Scope painting through `PaintScope`; brushes share only the same canonical ID2D1Device, never a different device.
`Test-NativeProbe.ps1 -Mode preferences` measures the same visible window with caching bypassed/enabled. `-Mode options`
checks the actual input/material paths. Keep raw submit-only reports separate from visible-window evidence.

Native settings layout/search/motion: `SettingsPages.cpp` defines the flat categories and related headings;
`BlockPainter::Cards` turns right-page headings into separate cards, keeping nested expanders inside their card.
`SettingsNavigation.cpp` builds the localized keyword/initial search index; `SettingsNavigationChecks.cpp` exercises
actual category targets, search shortcuts and translated names. `SettingsMotion.cpp` owns the cached Fluid plate and
open/close fades. `SettingsMotionChecks.cpp` records actual clock-driven card/page frames, input gating, disabled
motion, dark mode and hide cleanup through `-Mode preferences`. `-Mode options` includes navigation/input checks.

Native squircle/folder icons: `shell/Icons.cpp` keys themed entries by source, size and app identity; keep plain
entries separate and allow missing sources to retry. `ui/IconShape.cpp` owns the app mask and shared unit outline;
`launcher/FolderIcon.cpp` scales manual/automatic child grids to that outline. AppDrawer uses one 48-DIP slot for apps
and folders, Start uses 40. Clear the cache before refreshing all docks after a preference/editor change.
`Test-NativeProbe.ps1 -Mode icons` exercises identity rules, off/on, transient source availability and actual folder
pixels at multiple sizes; it copies an inert executable for its shell icon and never runs that copy.

Native expanded Now Bar behind a window: `launcher/NowBarOrder.cpp` reasserts order on expansion and coalesced
foreground events, only while expanded; it skips own-process foreground panels, other monitors and fullscreen.
`NowBar::Message` prevents accidental demotion during expansion. Fold/conceal/destruction unhook; a queued message
checks current visibility/state. `-Mode nowbar-order` tests same-size host expansion over an opaque owned cover,
real demotion, focus/rectangle preservation and stale-message cleanup. No polling or per-frame order repair.

Native Alt+Tab / active window behind another: `shell/WindowActivation.*` owns root/modal normalization,
host-frame response probes, content focus, independent input queue links and the guarded one-shot retry.
`AppWindows::ActivateWindow` retains Task Manager/admin/flight routing; `WindowSwitcher::Finish` cancels only the
source menu before requesting activation. `Test-NativeProbe.ps1 -Mode activation -Timeout 120` tests only owned
ordinary/modal/cross-thread hosted/nonresponsive windows and the actual switcher commit. Windows may deny initial
foreground setup: its orange fixture then waits up to 90 s for one physical click. This is a test precondition,
not permission to inject input or manipulate real app windows. Read summary then failed activation-checks.json.

Native output device icons: `system/OutputDevices.*` owns shared name/model matching (bounded immutable-profile
cache). `ui/OutputIcons.*` draws original single-unit speaker and earphone/headphone/DAC silhouettes with cached
geometry/brushes. OutputKind and BudsSymbol::Output route HUD/sliders/media/selector/widgets; direct Galaxy toggle
art still uses the installed Samsung mask. `-Mode output-devices` checks matching, real pixels and cache lifetime.
Muted volume paths must keep the output name: PillSlider passes the mute state to DrawOutputBuds, which overlays
OutputIcons::Slash on the same model. The selected output row does likewise. Internal/unknown analog speaker names
return false so the original level/mute glyph survives. Pixel checks compare base retention plus added slash at
18/32/48 DIP; dedicated muted galleries and actual classic/glass slider frames accompany the report.
Anonymous analog/USB endpoints cannot identify the attached speaker model; do not guess it from USB alone.

Native Buds images: `system/BudsModel.*` normalizes public/internal/Korean model names. `ui/BudsSymbol.*` reads the
installed Galaxy Buds mask (max96 px, retried on failure); widgets own their symbol and use the device name even in
narrow layouts. `NotificationImages::ReadXml` keeps the square sender icon and, for Buds only, separate uncropped
hero/inline artwork; `NotificationFeed::ReadPictures` retains full art for six newest Buds notices. `BudsPopup` lays
the full image under its header, caches device-owned bitmaps and retires them on hide. `-Mode buds` checks actual
XML/file decoding, wide/tall edge pixels, Korean aliases, both widget render paths and resource reuse. OEM art stays
in the installed packages; do not ship it in the repo.

Native pinned Windows tray icons (#34): `system/PinnedTray.cpp` owns the MTA worker/events;
`PinnedTrayRead.cpp` filters current XAML NotifyIcon/classic notification-toolbar peers and validates actions.
`TrayPixels.cpp` captures the still-masked source with reusable resources. `dock/PinnedTrayView.cpp` owns inline
geometry/artwork/input for normal/four-edge Dock or TopBar; `TrayPanel::TogglePinned` is its compact more popup.
Run `Test-NativeProbe.ps1 -Mode pinned-tray`, read summary then `pinned-tray-checks.json` on failure. The33 cases
use an owned UIA source only. Never automatically invoke a real Explorer icon or change its Windows pin state.
No change means no UI publication; hidden hosts must stop capture. Actual OEM callbacks/menus are owner checks.

Native Dex power state: `TopBarPower.cpp` caches battery state, handles an actual power broadcast through TopBar's
right window and uses its existing one-second clock as a missing-event fallback. The charging capsule reuses
BatteryPill with expanded width/height limited to the existing status host; it never opens another window. Hidden
Dex lower status must not run Dock::PlayCharge. `Test-NativeProbe.ps1 -Mode topbar-power` exercises owned messages,
real timer fallback, duplicate/unplug/suspend/hidden/disabled cleanup and captures the exact right host. Hardware
connection timing still needs an owner charger check.

Native topbar artwork/stale app logo: `dock/TopBarArtwork.cpp` owns one cover and up to three notice bitmaps,
bounded to96px and scoped to the canonical Direct2D device. Same-app logo changes must compare the image source,
not only the app list. `-Mode topbar-art` checks actual changed pixels, redraw/charge reuse and hidden/retired
cleanup. Hidden redraws must not recreate images or resample cover palettes.

Native flight fixture interference: `Island::ProbeMedia(sample, true)` fixes the owned flight target only on
isolated data; live media/audio/power/activity messages cannot replace that scene. General Island behavior remains
live. `-Mode flight` deliberately sends an owned volume notice and saves fold/restore frames. Keep the initial
failure/negative reproduction; a passing fixture is not verification of a real player's callbacks.

`-Mode activity` / `chips` require an isolated Clock hive and recording folder. The native probe runner supplies
them under its report directory and restores the environment. A missing override returns no Clock file by design;
never point WriteSample at WindowsAlarms. `-Mode launch` simulates arrival on owned windows without launching apps.

`tools/Measure-Runtime.ps1` reads only the specified running app, its recovery helper, counters and `live-state.json`. It does not open panels, alter preferences, force GC, trim memory or change power/security policy.

For C++, add `-Native`: the sampler verifies the exact main/guard executable and reads only state bits from the
owned control window. `native/tools/Test-NativeSession.ps1 -Mode Runtime -Scenario Fresh` (or `Used`) creates the data
copy, settles the normal message loop, measures, then restores the installed app. Used retains sample media after
the full panel workload. Open panels or changed UI invalidate an idle comparison; the administrator helper is excluded.
Use `-DesktopProfile Desktop` or `Dex` for matching copied profiles; `Owner` preserves the copied choices.
The runner defaults to `native/out/OneTaskBarNative.exe`, not a stale channel subfolder. Used/Full must have45 panel captures, one for every placed widget and five additional topbar captures when enabled,
a complete-workload marker and no settled timeout. Stress requires all nine named launcher captures plus the five
topbar captures and topbar completion marker when enabled. Settled snapshots wait for the actual finite
opening clock; intentionally named motion frames keep their fixed offsets. Active playback is distinct from pure idle.

```powershell
./tools/Measure-Runtime.ps1 -Executable 'C:\path\OneTaskBar\App\OneTaskBar.exe' -Seconds 30
```

Compare matching media, monitor and visible-panel states. `totalWorkingSetMiB` includes shared resident pages; `privateWorkingSetMiB` is private resident memory; `privateBytesMiB` is committed private memory, not RAM in use. CPU is normalized across logical processors. Do not claim the 150 MB total-RAM goal from private memory alone.

Wave and marquee motion use compositor frame callbacks only while moving. Marquee endpoint pauses sleep on one dormant timer; paused/hidden waves detach after their amplitude settles. Desktop overview reuses its hidden shell but releases every native thumbnail on hide. Resize work is coalesced; switcher selection alone must not force layout or reposition every preview. The existing motion/lifecycle probes cover these boundaries.

Settings navigation captures only its outgoing viewport, then starts the incoming translation after queued scroll/layout changes. Cancel the old `SmoothScrollViewer` offset clock on content changes; Back restores the home offset without rebuilding its cards. `SettingsMotionChecks` covers transparent gaps between cards, interrupted scrolling, queued cancellation, disabled motion and releasing the temporary frame. Check the viewport transform as well as the window root.

The activation fixture must put its own source window in the foreground first; it normalizes a hosted foreground to the outer frame for setup. Samsung Notes' `Windows.UI.Core.CoreWindow` can time out WM_NULL while its `ApplicationFrameWindow` is responsive. Probe that frame and activate the actual CoreWindow when needed. Source/target queue links can be denied independently; keep successful links, attempt normal activation, and always detach. No simulated Alt key, foreground-timeout registry changes, elevation or general-use SwitchToThisWindow fallback is used.

## Boundaries and compatibility

- Isolated fixture data must not use the installed application's data directory. `Test-UI.ps1` creates a fresh directory for each run and restores `ONE_TASKBAR_DATA` afterward.
- Live diagnostic signals in `Program.cs` are different from isolated fixtures. The shared runner intentionally excludes signals and hardware-changing probes.
- Floating notifications, Alt+Tab and window previews share the Quick panel material. The output selector has its own dark gray palette. Keyboard HUDs share Quick Settings' unfilled slider brush and underlying panel tint. Notification chrome uses the panel text palette; capsule content retains its local contrast palette.
- UI 9.5 changes glass material, not the established filled volume/brightness slider shape. Preserve 1×1 circles, pill buttons and the 8.5/9.0 switch.
- Notification images remain native resolution up to 256 px; evict inactive app caches. Current-video artwork consent must remain scoped to the authorized track.
- A normal restart/install and published asset verification are separate from fixture success. Preserve settings and use exact tested CI bytes for releases; do not overwrite existing release tags or assets.

UI review: launch the installed app with --desktop --review-ui, then use --open-panel notifications|quick|start|search. Review mode exposes owned surfaces to the capture tool; restart without --review-ui afterward. Review expires after two minutes and restores shell exclusion even if a review is interrupted. Normal sessions and fixtures retain hidden tool windows. DockShellChecks covers task-list style recovery, externally moved docks, browser edge interception and four-edge tray placement.

Desktop overview and tray fixtures create their own source windows. They never send desktop-switch shortcuts, close user windows or invoke the real tray. Test the real desktop shortcut and tray callbacks separately. Tray review mode writes provider labels/IDs to a local `tray-provider-review.json`; keep it private. Normal mode records counts only. No process injection or shell patcher is used. Explorer's original window styles/opacity are restored when the popup closes and by the recovery helper after a crash.

Dynamic Island is opt-in. It uses existing shell media, audio, power and accepted notification updates. One expiry timer handles transient status and notifications; it does not poll while idle. `ArtworkPalette.IslandSurface` caches a small frozen render of the shared media-player artwork blur. A black gradient blends the header into that surface; the content row stays transparent. Volume and brightness use `PillSlider`. `IslandNotificationView` reuses the normal popup gate and original activation callback without another history reader. Manual level changes take priority over a visible notification. A 32-DIP native appbar protects the compact capsule. When the dock is at the top, `IslandSafeArea.Bottom` reserves the lower edge and `DynamicIslandLayout` anchors every resize frame to the bottom; other dock positions retain the top reservation. Blank host space stays outside the native input region. Collapsed media shows artwork and activity bars, with its title in expanded controls only. The island remains visible outside fullscreen; fullscreen and shutdown remove its reservation. A process-bound lease recovers the reservation after a crash. Keyboard feedback falls back to the normal HUD on another display or during fullscreen. Hidden media releases artwork and animation subscriptions; disabled mode creates no island window. `ShowNowBar` independently controls the dock capsule and its reserved space, without disabling shared media or the island. Trackpad remapping is absent; desktop overview selection applies to the dock button and physical Win+Tab only. The native work-area fixture records whether Explorer is available; headless CI still runs pure geometry and lifecycle checks.

Buds model names and runtime assets are resolved in `BudsDeviceData.cs`. Galaxy Buds 7.1.8 calls Buds On `BudsAble`: both names map to `BudsOn_IMG_Connect.png` in Samsung Settings and `ic_able_left_dark.png` in Galaxy Buds. `Assets/Home/Able_Black.png` is the connection-art fallback if Samsung Settings lacks it. OEM images are never bundled. `Feature857Checks` covers public/internal/Korean endpoint names; `quick9-probe` renders the installed symbol families. Package lookup backs off for five minutes and re-resolves a removed package path.

Windows settings search targets live in `WindowsSettingCatalog.cs`. The existing first six topics stay unchanged. Modern pages use registered `ms-settings:` URIs; classic panels and MMC consoles use fixed System32 paths and separate constant arguments. Query text only filters the catalog. `WindowsSettingChecks` covers Korean/English/initial aliases and launch routing; `launcher-keyboard-probe` checks real result labels and navigation without opening management tools or changing system settings.

Native DeX reference geometry: dock/DexLayout.h owns measured DIP metrics; DockDex.cpp draws/hits the same grid and navigation targets. TopBar::Height/PanelTop also drive fullscreen safe area and top-anchored LauncherPanel placement. Test-NativeProbe.ps1 -Mode dex checks reference coordinates and actual owned surfaces without global input or appbar reservation; -Mode topbar-power/art cover charge and cached logo bounds. Compare the normal-loop -DesktopProfile Dex captures for material/anchors. SaveProbeWindow is a screen crop, so a transparent unreserved fixture can show the real app below it.

Native reference Quick/glass/fullscreen: QuickPanel.cpp uses the notification panel's stacked H:mm:ss/localized-date header (66 DIP), preserving kHome as a house. The713-DIP panel size is gated at Glass95. material::GlassEdge is the shared restrained contour; WidgetPresent.cpp keeps explicit per-widget colours. WidgetBriefingTile.cpp reads only local time and existing configured weather through kRefresh. WidgetClockTiles.cpp owns white analog dials. FullscreenMedia uses MediaCard::SetPoster(edge,false) to avoid a second plate under its controls; optional Ids.repeat connects MediaSession Repeat without altering other aggregate callers. -Mode reference-ui captures Quick over an owned backdrop; -Mode fullscreen includes450x900 owned-window captures; -Mode widgets checks all catalog kinds. Explorer child widget creation can be denied(error5) in the restricted test process; run the same isolated fixture in the normal user context before attributing it to app code. Never redirect it to live data.

Native media app logo blur: ui/MediaLogo.cpp calculates physical raster size from the live D2D transform/DPI; MediaCard supplies compact/poster logical edge sizes. Keep source resolution per player and successful bitmap caching in Icons; do not reload the catalog every wave frame. PackageLogoFile accepts a desired resource size, while Icons avoids decoder upscaling. -Mode media-logo checks real raster dimensions/cache and compact/poster captures at DPI/zoom combinations; -Mode icons covers theme/folder regression.

Native jagged dock/panel/notification edges: gfx/Surface root must inherit CompositionBorderMode_Soft, separate from Direct2D per-primitive AA. Paint resets atlas DPI to96 and applies host scale once. SetGlassShape cache must include squircle identity. -Mode render-quality uses real geometric compositor clips over an owned solid background, records hard/soft coverage at100/125/150/200%, tests shape cache and paint state. Text-AA DEFAULT is valid on the premultiplied compositor target; do not require an explicit GRAYSCALE getter value. -Mode notice/reference-ui and the normal panel session are visual regressions.

Native media image churn/retention: ui/MediaArtwork.cpp owns canonical-device/source bitmap and tint/shape caches; a borrowed atlas context is not a resource-domain key. Stop and WM_SHOWWINDOW(false) of Quick/notice/top-media release artwork even when paused. Now Bar folded DrawSurface remains visible and keeps its artwork; Update(shown=false) alone must not retire that visible background every refresh. -Mode media-art tests2048px images, same/different devices, real submissions and retirement/reopen. FullscreenBackdrop.cpp caches the diffuse wallpaper once per open and frees it on close. For release packaging, Build-Package.ps1 -Executable requires matching -ExpectedSha256 and resource version, then verifies setup/ZIP payload identity without recompiling the measured app.

QuickPanel kHome opens One TaskBar settings and retains its home/house glyph in every version (owner preference). In nowbar-order, settle a newly shown nonactivating cover before establishing topmost overlap. Record created/visible/topmost/position-success and actual relative order; API success alone is not proof that setup occludes the host. Dispatch the actual queued retired order message separately from unrelated asynchronous window refreshes when testing its no-raise policy.

Quick time/date follows NoticePanel::Content header: H:mm:ss, date below,28 semibold/12 normal,22 top/25 left,66 high. Board begins below the header. Use reference-ui for actual pixels, touch/options for displaced layout/input, and the normal panel workload after changes. The house glyph is an independent owner requirement.

Native per-display widgets: desktop/WidgetDisplay.* stores NativeWidgetDisplays profiles by stable interface identity, inheriting old global material values for untouched fields. WidgetSettingsMonitor is the settings selection. DesktopWidgets loads each screen's enabled/glass/opacity/blur; WidgetEditing default/arrange actions scope to the selected monitor and preserve other/unplugged rows. Explicit disconnected widget identities never spill onto the remaining display. -Mode widget-displays checks two synthetic identities, real data saves/default generation and actual settings callbacks; -Mode widgets/options cover real surfaces and pointer/touch sliders. A settings slider must be checked against its selected profile, not the old global WidgetOpacity.

Quick footer: UI95+ editing remains in the header; pre95 keeps its only footer editor. Notification footer target is80DIP in95+, centred text. Preserve kHome and the notification-style clock independently.

Native search MRU: search/RecentApps.* records after successful LaunchApp, merges current process starts on SearchPanel::Load, canonicalizes registered/executable IDs from resolved pin data and ranks at most12 (history64). Unknown standalone apps keep launchTarget instead of shell:AppsFolder. No idle scanner. -Mode recent-apps validates persistence/order/aliases and the real search scene without executing fixture apps. Preserve malformed history files and C# tick format.

Fullscreen folded colour: FullscreenMedia caches capsuleTone from ArtworkPalette.dominant separately from the expanded background wash. Cache contrasting ink on cover change; Fluid transport faces must contrast with that ink. Fullscreen fixture folded landscape/portrait images expose white-on-white control regressions.

Native topbar output label/icon: dock/MediaDrop.* renders the player; TopBar passes its existing AudioWatcher.DeviceName before Play and after kDeviceMessage/Rebind. SetOutput skips unchanged metadata. -Mode topbar-output tests actual read-only metadata and synthetic device scenes/owned output-button routing, without changing physical audio or media playback.

Native expanded Island overlap/thumbnail: island/IslandOrder.cpp owns visible-card foreground/order policy; WindowPos guard keeps topmost without activation, WM_SHOWWINDOW queues with showing=true because WS_VISIBLE may not yet be committed. Fold/hide release foreground/outside hooks; stale posted messages recheck state. IslandMac/Squircle register kCover after header and before transport/seek; Press folds then MediaCard.OpenApp. -Mode island-order uses an owned cover and inert opener, no real media commands.


Native loading orb: LauncherPanel tracks orbTucked while FluidLoading is true, clips an11-DIP ring at(width/2,-4), then fades/withdraws upward. Long waiting must not enter the legacy nonloading arrival8s expiry. HideNow clears ring state; RestartOrb resumes at the top. -Mode loading covers actual renderer and controlled lifecycle without scanning radios.


Native connected Samsung toggles: QuickPanel checks linkedState before static QuickToggles handlers. system/LinkedApps owns a demand-only joined reader; present PnP nodes plus SamsungLink.cs log events distinguish real connection from installation/pairing. Latest Camera close/toggle/shutdown and Storage tooltip must clear stale state. Buds uses connected BT names or the active Buds endpoint. -Mode linked-apps covers parser/worker/actual Quick states and captures without changing devices.


Native component monitors: DockDisplays::Plan unions DockMonitor, NowBarMonitor and StatusMonitor. Empty component follows dock; @all/all, @primary/main or stable interface ID. Disconnected selection falls back to primary. Dock::SetDisplayParts hides app/start/status separately, no appbar for component-only hosts. NowBar displayAllowed participates in enabled separately from Conceal; DockLine gates activity chips on every host. -Mode display-parts covers synthetic policy and actual owned visibility/settings callbacks; physical transfer remains separate. Settings fixtures must supply Context.status even if a no-op.


Native bottom-left alignment: DockAlignLeft -> style::DockBottomLeft (bottom/non-Dex only). Apps start at64, start piece at12. LiveActivityLayout defines responsive centre room; NowBar::Fit and ActivityChips centre the full group. CentreRoom is only a planning limit: reserve the actual compact-media plus visible-chip width, or chip bounds without a trailing gap when media is absent. SplitOverflow already leaves12DIP; do not subtract that gap twice at its activity boundary. The overflow key stays reachable in a tight row. -Mode dock-alignment checks actual geometry/callback plus synthetic widths.


Native reference Now Bar: NowBarStyle1(default95+) draws NowBarReference.cpp;0 retains classic. Body164x44DIP, same dock thickness;32DIP circular cover has equal6DIP vertical inset and is drawn above the ribbon. Title clip49..152, short title on play88; previous60 and next120 have independent non-overlapping targets. Marquee scrolls long titles. DrawReferenceWave uses a continuous phase/amplitude envelope: larger filled ribbons sink and fade over about .5s on pause, then release their frame callback; quick resume preserves height. Clamp sin endpoints before fractional pow. Canonical-device brushes retire on hide. The paused long title takes over its own timer after the wave clock stops; paused short title has none. Place caches referenceWidth; never call Fit/reserve/activity::List on every ribbon frame. Expand/collapse staggers width/height and content; snapshot opacity before reversal, retain compact title through its fade. -Mode nowbar-reference checks45 actual-pixel, intermediate geometry, reversal, control and lifecycle cases with captures; classic/disabled modes remain covered.


Native media CPU while panels are closed: NowBar::Place must shrink a settled folded host to its actual capsule bounds. Keeping the expanded-player transparent canvas repaints that full area at the display rate. Motion/flight retains its union until settled. Hiding an expanded owner must clear moving after the final FrameClock stop; otherwise Retarget can skip its restart on return. -Mode nowbar-reference and nowbar-order cover conceal/reopen and interrupted expansion.

Native paint-time metadata/text work: AudioWatcher caches the default endpoint friendly name at Rebind and uses existing notification messages for device/name changes. Marquee retains its DirectWrite layout and canonical-device brush until text/size/device changes or Rest. -Mode power-cadence checks actual submissions and metadata-read counts. DetailPanel suppresses its duplicate scanning timer while LauncherPanel::HasLoadingClock owns delivery. Optional ONETASKBAR_FRAME_PROFILE requires an isolated data folder and writes only callback type/timing; normal runtime does not profile. Measure-Runtime reports the actual FrameClock rate when the owned control signature supports it; it is not a monitor-refresh measurement.

Native component-only display fullscreen: such hosts have no appbar notification. DockComponentFullscreen.cpp watches foreground events only while needed and reuses placement events to detect same-monitor fullscreen geometry; ordinary captioned maximize stays excluded. -Mode display-parts checks an owned cover with no appbar. Actual cross-monitor event delivery remains a separate physical check.


Native folded Now Bar thumbnail: the reference cover shares kCapsule instead of kArt. A folded cover expands; only expanded MediaCard art/title opens the source app after folding. Keep play/next targets independent and ahead of the body hit area. nowbar-reference routes owned clicks with an inert app callback, covering both actions without launching another app.

Normal runtime workload after unplugging a widget display:0 widget captures can be correct owner behaviour, because explicit disconnected identities do not move. Keep that failed complete-workload result; do not relax the widget coverage gate. Test-NativeSession -WidgetProfile Primary explicitly remaps only the copied existing slots and display defaults to the primary monitor, leaving Owner as the default. Compare only runs with the same widget/desktop profile and media state; the sampler records AC/battery state and actual frame ticks when supported.


Native excessive maximize gap after external-display/DPI change: DockAppbar.cpp owns reservation state. Check current monitor bounds even when its handle/thickness is unchanged; release/re-register after topology changes. Coalesce WM_DISPLAYCHANGE/WM_DPICHANGED reflow until Surface placement finishes. ABN_POSCHANGED must negotiate current position; the reservingBand guard rejects nested shell callbacks. Never set SPI_SETWORKAREA as a workaround. -Mode work-area exercises real Dock with injected shell calls, while normal installed geometry verifies actual work bounds.


Native generic live notifications: LiveNotification parses ongoing XML semantics; NotificationFeed enriches exact sender/id through the existing read-only StoredXml path only with accepted listener access. NotificationActivities owns stable source keys, revision dismissal and per-record canonical-device artwork. LiveActivityView renders brand-coloured cards; ActivitySelection exposes entries beyond compact capacity. DB/WAL write events can refresh data-only updates, SHM reader events must not trigger a loop. LiveNotificationWatch blocks while inactive and joins on owner retirement; isolated probes disable the real Windows directory and test private files. -Mode live-notifications covers31 cases. Source fields unavailable in Windows remain unknown, never a fabricated countdown.

Native Clock direct controls: activity/ClockControls.* matches exact package + unique TimerViewGrid/TimerNameText; ClockCommand.* owns the joined UIA worker. ClockApp reads only the app hive, including timer ID/name; Activities merges completion and bounded resync. ActivityChips and Island hold gestures retire on movement/cancel/hide; shared LiveActivityView::ClockCard draws buttons. ClockFlight extends the one MediaFlight via targetForWindow, never adds a competing controller. -Mode clock-controls uses owned native UIA buttons and inert card actions; -Mode flight includes owned Clock-chip arrival/restore. -Mode clock-inspect reads existing Clock metadata only (normal context is required to see the installed app). UIA labels/IDs can change with the Clock package; fail ambiguous/unavailable targets and show hold-to-open guidance.

Native dock length motion: DockRowMotion.cpp owns the temporary rowKey spring, MoveRow/PlaceRow/SettleRow. DockLayout and LayoutSide supply target physical rectangles; DrawApps uses rowExtent for the current rounded tail. startDip/topDip and laidOut describe current geometry. Never run a second layout timer or retain a large host. Stop on conceal/auto-hide/destruction, snap on monitor/DPI/edge-plane changes. -Mode dock-row-motion checks intermediate actual bounds, reverse continuity, plate/input extent, lifecycle and disabled motion. Alignment capacity checks assert after settling.

Native output chooser from live activity: NowBarOutput/IslandOutput create ActivityOrigin leases; callbacks open DetailPanel::OpenOutput. LauncherActivity owns transient monitor/source placement, BeginUnfold consumes the source Bud with explicit Attachment, closing returns to it. FluidUnfold plain mode is UI95 geometry/material only; do not expose Fluid artwork in stable. Surface::SetPresentation gates root opacity/input while source lease is active; weak/generation callbacks retire safely. -Mode activity-output checks owned real button routing, monitor/edge anchoring, return/interrupt/disabled motion, ordinary page reset and source/destination retirement. No real audio mutation in fixtures.

Native reference squircle deck: IslandSources maps keyed generic identities and cached order; IslandDeck renders overlapping headers/front card, IslandGestures owns swipe/wheel/hold and direct-button priority. Caption caches normalize nullable loc::Locale() to empty string before storing it. Island::PlaceHost shrinks folded host and grows for deck; output/flight use CardBox rather than whole header stack. LiveActivityView::ClockCard is shared with bottom chips. -Mode island-reference checks24 source/gesture/locale/cache cases; pair with clock-controls, island-order, activity-output and flight. Inspect real frames; owned fixtures do not prove physical touch or all external apps.

Native Island reference refinements: media-only compact180x30, Clock124x30, camera gap36; never let scrolling text enter the centre. CompactWings mirrors the two content regions. Owner clarified the media cover with an explicit image:40x26DIP at left+2/top+2, radius13 squircle ends (not a centred square). Artwork retains its aspect through crop-to-fill. CompactWing feathers moving text at both ends, with one device-cached mask released on hide. Expanded card exchange must finish its content/input fade before Island::Step retires the callback (minimum .5s for squircle). DrawLevel uses DrawOutputBuds(deckDevice) for device-specific and slashed-muted icons, with built-in speaker fallback; ReadDeck refreshes cached name on endpoint events. Reference fixture now34 cases, excluding queued physical input but preserving synchronous owned messages. Pump composition before sampling; bulk-copy pixels into a memory DC rather than blocking on hundreds of screen GetPixel calls.

Native alignment fixture isolation: CheckAlignment supplies48 synthetic app entries while a real row spring settles. Deregister only that owned fixture window's shell hook and drain its queued refresh before constructing the media/chip scene; otherwise unrelated window events replace the synthetic list mid-assertion. Assert the48-entry workload survives as well as actual bounds/capacity; do not relax the12DIP gap requirement. This is fixture isolation, never a production shell-hook change.
