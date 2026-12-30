# Native (C++) parity checklist

Goal (owner, 2026-11-29): the native app does everything the C# app does, with the same look and animation, including
every UI version. State: `[x]` ported, `[~]` partly, `[ ]` missing. "Ported" means built and checked as far as
`docs/HANDOFF-ARCHIVE.md` says for that entry, not that the owner has confirmed it. C# entry points are in `src/`.

## UI versions and motion
- [x] UI version choice (85 / 90 / 95) read by the dock, panels, menus and quick settings, changeable in native settings (`UIVersionPicker.cs`; no preview picture; Fluid not offered yet)
- [~] UI 9.5 material (`Glass95.cs`, `PanelMaterial.cs`): panels, dock, cards. Dark colour mode done for panels, popups and notification cards; the dock follows its light / dark glass; Fluid unchanged; high contrast missing
- [~] UI 9.0 material and motion: classic glass, flat cards, sliders, no row reveal or panel morph. Not compared side by side with C#; GlassMenu rows and widgets still 9.5-shaped
- [~] UI 8.5: grouped quick settings, classic media player and sliders. Missing: its edit mode (drag order, circle resize), theme toggle state
- [~] Fluid UI 10 (`Fluid*.cs`): tint, rim, card film, glow colour (presets, custom, wallpaper), readability steps and the settings choice done; panels unfolding from the dock part done (outline in its own window, with the wavefront mask, light band, opening flare and rim pulse); popups grow from the status pill and fold back; redesigned from the 2026-11-30 reference videos (native differs from C# here on purpose: colour field, iridescent rims, ring-to-element, split-off elements); light and dark modes, island arrival (black) and bead arrival of the small windows done; pointer light missing; panels compared with C# stills over one backdrop, motion checked on probe frames
- [ ] Liquid glass and still refraction options (`LiquidGlass.cs`, `RefractionGlass.cs`, `GlassLens.cs`)
- [x] 9.5 row reveal on panel open (`Motion.Reveal`): notification centre, calendar, quick settings pages
- [~] 9.5 button press spring (`Motion.Press`), launcher open / close, panel morph, dock hover / click bounce
- [~] Page transitions inside panels: settings pages, toggle group unfolding and notification stack morph done (mid-motion probe pictures); the calendar month slide is Dex-only in C# and waits for the Dex panels
- [~] Media window flight (`MediaWindow*.cs`: `MediaWindowAnimation`, `MediaFlightToIsland`): the playing app's window folds into the Now Bar capsule or the island and opens out again when this app restores it (own test window, recorded). Not tried with a real player, the island, a second monitor or real presses; a restore started outside this app has no flight. Missing: the app open / minimise flight (`AppWindowMotion.cs`)
- [x] Charging animation in the dock battery pill and its setting (`BatteryAnimation.cs`)
- [x] Animations off, light mode (no liquid edge, flare or pulse) and the 60 Hz limit (frame clock); not measured on screen

## Dock (`Windows.cs`, `Dock*.cs`)
- [x] Pins, running apps, order, drag reorder, context menu, window previews, tooltips, badge
- [~] Size (`DockScalePercent`) with settings slider, all four edges, monitor selection and secondary docks implemented; Now Bar and panels follow the pressed dock. Four-edge own-window geometry and UI 9.5 / Fluid screenshots checked. Selection/filter and routing/shared-session fixtures pass; actual second monitor, mixed DPI, hotplug, real appbars and side auto-hide not tried.
- [~] Auto-hide with reveal edge (follows the taskbar's own auto-hide) and maximised-behind-dock done; solid, picture and icons-only backgrounds and the tuned dock tint done; dock and Start custom blur radii 0/2/16/40 reach the composition effect and differ on screen (2026-11-30 qualification); adaptive ink done
- [~] Search / desktops buttons, status shortcuts and clock modes read from settings (task view opens Windows'); no settings UI; duo status icon missing
- [~] Overflow when full ("more" panel; seen on a probe with eight places, not pressed; no drag out of the panel, none in the Dex bar); drag an app off the dock to open it on a half or as a popup (`--drop-test` on a window of its own; no real drag tried)
- [x] Notification-count dot on the dock clock

## Launcher (`StartWindow.cs`, `SearchWindow.cs`)
- [x] Native addition: the output button of Start's media card turns Start into the output page in place; back returns to Start
- [x] Native motion pass: panel swaps on one sheet of glass, steady panel feet, settings open/close motion, gliding popups; the squircle island option is named "삼성 헤드라인"
- [~] Start: pins, pages, folders, recents, phone pane. Drag reorder and folder drops (data test and preview shots; no real drag tried). Missing: sizes
- [~] All apps: tree, folders, hide. Drag reorder and folder drops (same); Windows Start menu and automatic folders; the installed apps are read again at start and when the screen opens (new apps join, removed ones leave)
- [x] Search: apps, settings, files (Windows Search index, folder walk as fallback), web, the C# settings catalog
- [~] Icons: theme and squircle. icon editor (`settings/IconStudio`: five modes, own image, tile colour, size, PNG / ICO export; window checked on a data copy, nothing pressed)
- [x] Windows key options (native Start / search choice); the keys themselves not pressed

## Quick settings (`Quick*.cs`, `DetailWindow.cs`)
- [~] Board, toggles, sliders, media card, Wi-Fi / Bluetooth / sound / power pages
- [~] Edit mode (`QuickEdit.cpp`, 9.0+): move, resize, hide, add picker with search, reset, group order and extract.
      Missing: keyboard arrows on a focused widget, the UI 8.5 edit mode; drags not tried with a real mouse
- [~] Toggles (`QuickToggles.cpp`): theme, awake, animations, startup, slider scroll, the settings switches, Buds,
      devices and Samsung features. Missing: linked-device captions, Buds battery picture, the native-* switches only
      change the setting; the theme toggle changes the panel colour mode
- [ ] Per-app volume, output icons, Wi-Fi password and Bluetooth flows checked on device

## Notifications, calendar, media
- [~] Notification centre: a press opens the notification's own action (protocol link or toast activator, else the app) and a sideways drag dismisses it; neither tried with real input. Missing: connect window
- [~] Popups: shown by the native app in replace mode with Windows' toast masked (NativeNotifications off); checked with a real local test notification. A press opens its own action (not tried). The chosen notification sound plays (not heard; the setting is off here). Missing: compact popups
- [~] Galaxy Buds connection popup (`system/BudsWatcher`, `launcher/BudsPopup`): connect events, Samsung notice, island, model and full-aspect notice picture. Owner confirmed actual popup/widget images on2026-12-01 (#33); action buttons remain outside that image fix.
- [~] Calendar. Missing: wheel pickers
- [x] Now Bar side capsule (`NowBarSideCapsule`, off by default), inward-opening player, fullscreen media and its widgets. Checked on own-window probes; real presses not tried.
  - 2026-12-01 A1A5: opening reasserts topmost order even with an unchanged host rectangle. Expanded-only foreground events repair order without activation; fold/conceal/destruction remove the subscription. Both channels pass 13 owned overlap/demotion/lifetime checks; a real intermittent reproduction is not claimed.
  - A1A5 audio output icons: shared `OutputDevices` catalog covers generic earphones/headphones/speakers/DAC/display plus Pebble, Edifier R/MR/M/G, AirPods/Pro/Max generations and FiiO/iFi/Topping DACs. HUD, media, selector and widgets use it; speakers show one cabinet/unit at the owner's request. Both channels pass 43 matching/pixel/cache checks. Model recognition requires an identifying endpoint name; a generic analog/USB endpoint cannot reveal the attached product.
    - Owner follow-up: built-in/unknown analog speakers keep the original volume glyph; explicit USB/Bluetooth/external speakers keep the single-unit icon. Shared fallback checks now47/47 on both channels.
    - 2026-12-02: mute/zero retains the device icon with a slash in HUD, classic/glass sliders and the selected output row; internal speakers keep the old mute glyph. Both channels52/52, original pixels retained at18/32/48 DIP; actual slider and light/dark muted frames inspected.
    - Official product/3D-render connection popups and related cutouts were cancelled by the owner2026-12-02. Their uninstalled draft was removed; retain the existing Buds notification behavior only. Do not count those cancelled features as implemented or resume them without a new request.
- [x] YouTube high-quality artwork (`system/YouTubeArtwork`)
- [x] Volume / brightness HUD in place of Windows' own (OSD host masking not tried with a real key press); output-device icon and slider value numbers

## Island, top bar, Dex
- [~] Island (redesigned 2026-11-30 from the owner's videos, differs from C# on purpose): black MacBook-style pill, side circles, segmented volume/charge, media card, live activities (recording, timer, stopwatch). Squircle sub-option (`SquircleIsland`, shown only with the island on) as the phone videos. Missing: search growing from the island
- [~] Top status bar (`TopStatusBar.cs`, the default row): clock, media chip/card, capture, input language, notifications, tray, status capsule, adaptive ink,26-DIP appbar and settings. Charging stays within the capsule and updates on power events; owner confirmed actual charger behavior2026-12-01. Pinned tray icons are implemented below. Remaining older parity gaps include card morph, hover hints, halo and Dex caption keys; see dated qualification for fullscreen behavior.
- [~] Dex desktop style: the full-width bar (finder pill, start, app list, apps, desktops, show desktop), 42 DIP appbar, top bar with it, settings switch (probe picture on a data copy; not clicked). Missing: Dex panel sheets and motion, caption keys, snap menu, hover hints, light sheet palette

## Windows management
- [x] Alt+Tab switcher (`WindowSwitcher*.cs`): native strip with DWM thumbnails; keys come from the native keyboard hook (probe picture checked; Alt+Tab itself not pressed)
  - 2026-12-01 A1A5: native `WindowActivation` explicitly raises already-active windows, resolves disabled owners/hosted content, preserves input focus and independently releases queue attachments. One guarded 60 ms retry respects later foreground/input choices. Owned-window activation/switcher checks 27/27; real Claude/Samsung Notes confirmation remains separate.
- [~] Task view / virtual desktops (`DesktopOverview*.cs`): native overview from the dock button and Win+Tab (probe picture checked with one desktop; switching, adding and closing desktops not tried). Missing: the loading placeholder
- [~] Tray overflow panel with tray icons (`system/TrayIcons`, `dock/TrayPanel`): opens from the dock and top bar chevrons (probe: 26 icons). Missing: larger program icons, pre-XAML overflow; pressing an icon not tried
- [~] Elevated window support (`ElevatedWindows.cs`, `AdminMode.cs`; native `shell/AdminSupport`): an elevated helper copy in Program Files, started by its own on-demand task, brings forward / minimises administrator windows and hands Alt+Tab to the app; Task Manager restore and administrator close as C#. The switch asks for Windows consent. Not run: never turned on, so no part of the elevated path is verified (only the task definitions validate)

## Desktop widgets (`DesktopWidget*.cs`)
- [~] Clock, calendar, weather, power list, device care, player, search
- [x] Move (grid and neighbour snapping), resize, add, remove, tidy by drag and right-click menu; wallpaper or display change rebuilds (tested on a data copy; no real drag or right click tried)
- [x] To-do widget (`todo`, desktop form: list and finish, no input, as C#; picture checked on a data copy, no press tried)
- [~] Widgets on their own monitors (one display here, so only that was seen; a lone display also shows widgets saved for a missing one, unlike C#)
- [x] Widget gallery sheet with search, live previews and monitor key (probe picture; adding not pressed)
- [ ] Selection toolbar, corner-drag resize, quick-toggle widgets
- [~] Desktop menu entry (`shell/DesktopMenuEntry`): written only when the owner turns the switch, by a copy Task Scheduler starts outside the package; the switch shows the real registry. Not tried: never turned on
  - Superseding owner report, 2026-11-30: desktop-menu launch and administrator-window minimize/restore/Alt+Tab work on installed stage 1. Agent did not turn switches or approve UAC. Helper copy retains that installed version until the owner toggles it off/on.

## Settings and system
- [~] Settings window (`SettingsWindow.cs`, `Settings*.cs`): every C# section and row, UI version card, search, page and toggle motion, light and dark palettes; compared page by page with C# renders (UI Fluid). Not verified by real clicks: most rows, dropdowns, text fields, file and colour pickers.
  - 2026-11-30 qualification: isolated model round-trip covers 120 rows / 342 values (0 failures), with system actions routed to an inert host; 21 functional cases remain deferred. This does not certify every consumer. Sparse fullscreen action slots and transient file replacement fixed; open-reader, short-lock retry and persistent-lock preservation cases pass. See `.qa-data/native-release-qualification/rows-final-02/summary.json` and root VALIDATION.
  - Every settings row is on its own page; the "미구현 기능" page appears only while a row is marked missing (none now).
  - Lock-screen preset application ported to the C# Windows API on a worker. Factory, Unicode file resolution and missing-file handling pass; owner verified actual application on stage-2 installed build, 2026-11-30. Desktop preset behaviour retained.
  - Native stable major 9 caps the effective UI to 9.5 and hides Fluid while preserving saved UI=100. Generated PE/update versions agree for 10.0.2 A1A1 and 9.5.15 A1A1; new model and screen probes pass both.
  - Stage 3: 388 model/adaptor cases pass each channel; seven actual own-window input paths pass (dropdown/version, toggle, slider/save, masked input/Enter, search, charge preview). OS file/colour dialogs and runtime consumers remain separately qualified. Numeric counters/hours now translate in en/ja/zh; semantic loc checks pass without translating short syllables inside names.
- [~] Software update and about: the check against GitHub releases (stable or beta) and the version lines work. The installed copy has `업데이트 설치`: it downloads the release setup, checks the published size and SHA-256, and runs it quietly from a copy outside the package (the real download and install were not run). Languages (`Language`: auto, ko, en, ja, zh) apply at the text drawing and date sites (C# tables plus `LocNative.cpp`; two settings pages seen in English on a data copy, ja/zh checked as text only, other panels not looked at). Welcome window missing
- [~] Dock position and monitor: all four edges, all/primary/chosen monitor and secondary docks. Per-monitor media hosts share the session; panels follow the pressed dock, and the optional secondary-window filter follows window moves. One display; physical multi-monitor, mixed DPI, hotplug, real appbars and auto-hide not verified.
- [x] Galaxy Connect notifications as small bottom popups (probe picture; no real one received)
- [~] Emergency exit: isolated guard queue exercised with setting off/on; real main termination and exact taskbar/work-area restoration pass (2026-11-30). Physical Ctrl+Shift+Tab+1 not pressed. Startup task definition validates; actual sign-in, public native installer and UI Automation remain unverified/missing
- [~] Duo status icon, Windows tray choice, Start material without blur, window drop: ported; no real presses tried
- [~] Fullscreen safe area (`FullscreenBand`): black band with the status bar over browsers and players (`--band-test`); not seen with a real fullscreen browser
- [~] Island: both styles recorded with `--island-test` (sample track, timer, stopwatch); no real presses or real player
- [~] Liquid glass refraction: panel rims and notification popups, a still read before they show (panel probe on a data copy; the light-mode popup tint was changed after that shot). Missing: dock, Now Bar, HUD
- [x] Fullscreen media board: collapsed-screen widgets, two-row first-fit layout, quick launch keys, `media-screen`, app corners, in-place add/remove/resize/reorder and long-press editing. Native `--fullscreen-test` checks placement and data-copy edits and saves five screenshots; no real press or drag tried. Empty saved lists and unknown widget tokens survive.

2026-11-30 runtime qualification: both channels completed 52-picture full panel sessions; settled notification groups render correctly. Own-window flight checks cover Now Bar, island and disabled state with recorded frames. Silent-WAV notification/charge cues and Unicode geocoding work. No physical device change, sign-in, multi-monitor, commercial key or OS picker interaction was inferred from these fixtures; see HANDOFF and VALIDATION for exact private reports and retained failures.

### Release qualification: local optimization, 2026-11-30

The native blur cache is bounded to eight effect factories and cleared on graphics retirement. Both channels pass 41 actual variants, retained-brush rendering and the settings/material regression. Runtime sampler now checks native main+guard ownership and state bits. Fresh/used CPU: beta 0.0287/0.0802%, stable 0.0255/0.0325% of all 16 logical processors. Fresh private working set 143.10/141.33 MiB, used 204.06/177.63 MiB; shared working set is larger. No whole-process memory reduction or 150 MiB total-RAM claim. Elevated helper excluded. Exact hashes, invalid active-use sample and private report paths are in HANDOFF / root VALIDATION. Applied local beta D363CF19...288D626F. Native public packages/final hosted artifacts remain pending; physical/environment-dependent gaps from stage 4 remain.
- [~] Live activities (the former media capsule, `ActivityChips`, `activity/`): up to three beside the dock (two at least when tight), timer and stopwatch read (never written) from the Windows Clock app, screen recording detected from the video file a recorder holds open (ShareX's folder too). Checked with `--activity-test` and `--chips-test` pictures; a real recorder, ShareX stop, side dock and real presses not tried

### Owner item 7 — native touch, 2026-11-30

- [x] Shared touch routing, tap/scroll/hold-drag, direct sliders, cancellation, contact-aware launcher/dock/widget drag and context positioning. Existing keys/layout formats retained; Quick panning cannot modify audio/brightness via wheel behavior.
- [x] Owned-window packet checks 14/14, real settings input paths 9/9, full panel session 52 fresh images, no stall lines. Actual tile reorder writes only the copy; cancellation preserves saved order. Applied 2F9F16CE...FE4C1434.
- [x] Owner reports normal physical settings scroll, hold-and-move app drag and slider drag after applying item 7. Capture loss/secondary contacts remain packet checks; touch keyboard and additional displays are untested. Detailed hashes/reports/failure in root VALIDATION and HANDOFF. Items 8–13 remain active.

### Owner item 8 / issue #32 — Start phone-panel option, 2026-11-30

- [x] `StartPhonePanel` switch in 시작과 검색, absent key defaults on. Off removes the column and its hit targets, shrinks Start while preserving the app grid/pins, skips phone reads and releases cached images. On restores it on the next open. Native en/ja/zh wording included.
- [x] Beta/stable actual on-off-on checks, 940/662/940 DIP, 35/28/35 targets, cache release, restored data and unchanged pins; two beta pictures inspected. Settings model/storage 398/398 each; stable Fluid gate retained. Applied beta 0F60BA43...13765519. See HANDOFF and VALIDATION for exact hashes/private reports. No GitHub issue write/publication. Items 9–13 remain active.

### Owner item 9A — settings paint optimization, 2026-12-01

- [x] Per-window bounded text/layout and solid-brush reuse; same-device ownership, hide/retirement cleanup and no hidden repaint. Paired visible-window and nine actual input/material checks PASS. Desktop render submission 3.42→1.60 ms; widgets 1.51→0.82 ms, forty warm frames each. Measured helper creation calls fall to zero; no whole-product idle/RAM claim. Applied A6FF3679...85FD3D5; exact evidence in HANDOFF / VALIDATION.
- [x] Item 9 completed in the following checkpoint; the owner requested grouping inside the right page, with a flat left category list.

### Owner item 9 — settings cards, search and Fluid, 2026-12-01

- [x] Owner-corrected layout: flat left categories, right-side titled cards for related settings. Existing keys, category indices and defaults retained. Optional version preview, category descriptions and cached localized keyword/initial/keyboard-layout search with F3/Ctrl+F.
- [x] Beta Fluid cached field/rim, chained card arrival, title reveal and open/close fades; correct input gating, dark/reloaded palette, disabled-animation and stable UI95 behavior. Offscreen card paint skipped; hidden frame clock and paint caches released.
- [x] Both channels: 9 actual input + 13 navigation + 15 motion/state checks, paired paint/cache checks and 398 saved-value cases pass. Screens and actual clock-driven light/dark frames inspected. Applied beta 7AB1A1C5...5829280. Exact hashes, failure and private reports in HANDOFF / VALIDATION. Environmental actions are not implied tested; items 10–13 remain active.

### Owner item 10 — squircle and folder icons, 2026-12-01

- [x] Identity-aware themed cache, plain separation, retry after a missing icon becomes available and cache-clear before all-dock refresh. Icon editor refreshes secondary docks too. User rules and artwork retained.
- [x] Shared app/folder superellipse; 48-DIP apps/folders in all apps, 40 in Start, proportional 2x2/3x3 child grids. Geometry reused/released.
- [x] Both channels 18/18 actual bitmap/cache checks; comparison image and normal drawer image inspected. Full beta panel session 52 pictures PASS on the preceding build; final hashes/check scope in HANDOFF/VALIDATION. Applied beta 2338C6B8...9F24BDBE. Additional physical monitor verification remains unperformed. Items 11–13 follow.

### Owner item 11 — Quick notification key, 2026-12-01

- [x] 알림 › uses the same filled card as 배치 편집: matching white in Fluid light, selected material in dark/older UI. Same action/target.
- [x] Both channels full panel PASS, 52 fresh pictures each, zero stalls; actual Quick pictures inspected after the Fluid footer settles. Applied beta 27791228...33221119; exact hashes/reports in HANDOFF/VALIDATION. Items 12–13 remain active.

### Item12 / #33 — Buds pictures, 2026-12-01

- [x] Separate uncropped hero/inline source from the sender icon; bounded six-notice rich cache, wide/tall popup layout, bitmap reuse/hide cleanup. Existing action-button limitation retained.
- [x] Shared Korean/internal/public model names; actual installed model art in ring and bar battery widgets, including narrow bars; <=96px masks, bounded retry and graphics-retirement cleanup. OEM artwork is not bundled.
- [x] Both channels25/25 own-window/XML/pixel checks; actual widget icon differences239/167 px; final frames inspected, beta ordinary-notice regression exit0. Applied12A4EB5D...06F31F2C. Physical reconnect/real Samsung toast not inferred. Exact hashes/failures/scope in HANDOFF and VALIDATION.
- [ ] #33 Dex charging/icon delay remains next; #34 and item13 follow. This subsection does not mark the whole issue complete.

### Item12 / #33 — Dex charging, 2026-12-01

- [x] Immediate topbar power events with existing1s fallback, unchanged-state cache, charge growth inside the same status host and sibling fade. No hidden/standalone window or animation left in the hidden Dex lower dock.
- [x] Both channels22/22 own-window/event/timer cases, unchanged bounds/window count, duplicates, unplug, suspend/resume, hidden/disabled state and retirement; actual cropped phases inspected. Four-edge regression16 pictures, exit0. Applied beta1CA5D983...490A8DE6; exact hashes/scope in HANDOFF/VALIDATION.
- [~] #33 implemented in code (Buds subsection+capsule fixes); physical reconnect/real toast/Dex charger feedback remains pending. #34 and item13 remain active.

Owner #33 hardware feedback (2026-12-01): **both normal** for real Buds popup/widget and Dex charger reconnect/instant bolt/in-host charging effect on1CA5D983... . Physical checks above are now complete by owner report. #34/item13 remain.

### Item12 / #34 — pinned Windows tray icons, 2026-12-01

- [x] Read selected visible Windows notification icons on a worker, keep order/status art and existing hidden-icon chevron; inline normal/side Dock or Dex/TopBar, one root host, compact more panel. Unchanged artwork/frames are reused and hidden hosts stop capture.
- [x] Own UIA fixtures:33 cases per beta/stable, masked3000px source, live colors, contrasting monochrome ink, left/context actions only on owned controls, stale-key/cancel protection, off-screen source, more, four edges/Dex, lifecycle cleanup and copied settings restore. Artifacts/reports in HANDOFF and VALIDATION.
- [~] Installed beta1BC4E49D...02214F7, owner real pinned-app/menu feedback pending. Current PC had no confirmed third-party pin during read-only inspection. Windows10 shell, second display and mixed DPI are not certified. No Windows pin or GitHub issue state changed. Next: item13 broad debugging and runtime measurement.
  - Owner replied **no pinned icons** on2026-12-01. Feedback is complete; real third-party pin callbacks remain unreached, rather than passed. Windows pin choices were preserved.

- [x] Item 13 audit (2026-12-01): topbar artwork reuse, narrower tray-source events, 50/50 model matrix, session runs after two script fixes, beta F1A0BB03... installed.
  - [ ] One unexplained Dex recovery work-area mismatch (not reproduced in 5 reruns); real input, second monitor and mixed DPI unreached.

- [x] 2026-12-01: notification list scroll, island low volume bar, fullscreen media using the live activity player (A1A3).

- [x] 2026-12-01: tight-cornered icons take the squircle outline; settings window follows the monitor's scale; Fluid animation speed option (`FluidSpeedPercent`, native only).
  - [ ] Real monitor swap not reproduced by the agent; owner (2026-12-01): the settings window opens normally.

## Native widget additions (2026-12-01, beyond the C# app)

Multi-selection and group move; per-widget colours with Fluid arrival and press motion; click-to-open with a chosen app or file; date, year progress, system load, network, drives, favourite apps and photo widgets; new default layout; gallery by category. Own-window and data-copy checks only; real presses unverified.

## Owner reference UI update (2026-12-02)
- [x] Reference DeX dock/topbar metrics, three navigation targets and top popup/media anchors; owned geometry, artwork/power and normal-loop DeX workload checked.
- [x] Quick clock/date matches the stacked notification header, and the One TaskBar action keeps its house glyph; UI95+ glass grouping; shared restrained glass contours, white analog dials and optional Daily briefing (21 widget kinds). Owner layouts and explicit colours retained.
- [x] Fullscreen poster/date/clock/output/round transport with capability-gated repeat, portrait layout and diffuse wallpaper cache.
- [x] Media app logos use transformed physical size; common composition clips antialias across100/125/150/200%.
- [x] Large artwork reuse/retirement checks; before/after idle CPU/RAM recorded without claiming a consistent whole-app reduction. Final QA/package/publication evidence follows in HANDOFF and VALIDATION.
- [ ] Physical mixed-DPI monitor transfer, real Repeat integration with each player, new widget physical input and installer/update/uninstaller end-to-end remain unreached.

- [x] A1A5 final local validation:64-case matrix plus affected clock/input reruns, exact-byte normal Desktop/DeX/runtime/recovery8/8,16-file packages and Defender3/3 per channel. Publication record is in HANDOFF; unreached physical/integration cases above remain open.
- [x] Published [9.5.15 A1A5 stable](https://github.com/Bundelldebug/OneTaskBar/releases/tag/v9.5.15-A1A5) as latest and [10.0.2 A1A5 Beta](https://github.com/Bundelldebug/OneTaskBar/releases/tag/v10.0.2-A1A5-beta) as prerelease, target2a8c1ca; all remote asset digests verified. Reference request complete; physical/integration limitations above remain open.

## Native follow-up features (2026-12-02, A1A6 local)
- [x] Display-specific widget visibility/materials and selected-display layout actions, preserving disconnected layouts. Legacy global defaults inherited; profile13 cases and21-kind regression both channels. Physical display transfer remains untested.
- [x] Render/event optimization preserving motion/input; tucked loader; Samsung link state; independent Now Bar/status display selection. Final runtime evidence and physical limitations are recorded in VALIDATION.
- [x] Quick UI95+ footer editor removed in favour of the header action; notification target widened to80DIP. Both-channel captures and input fixture pass.
- [x] Search recommendations refresh by recent native launches/observed running starts,12 maximum, exact registered/path deduplication and64 saved uses;20-case/actual-scene checks both channels.
- [x] Fullscreen collapsed capsule takes the cover dominant colour, with cached contrasting text/controls. Both-channel full/portrait fixture passes.
- [x] DeX/topbar expanded player displays the actual endpoint name and shared model icon; existing audio event updates it without an extra watcher.12 checks per channel and captures pass.
- [x] Expanded Island retains nonactivating order; visible-card subscriptions retire on hide/fold. Thumbnail opens its media app in Mac and squircle styles;31-case owned lifecycle/input checks per channel and flight regression pass.


2026-12-02 A1A6 item8: common Fluid loading indicator is tucked into the top edge instead of crossing row text; completion/refresh/hide verified in isolated loading fixtures. Stable95 preserves its feature gate. See VALIDATION.md for exact executable hashes and scope.


2026-12-03 A1A6 item9: Second Screen, Storage Share, Camera Share and Galaxy Buds Quick tiles reflect detected connection and device caption. Demand-only cached reads; no permanent background polling. Synthetic connect/disconnect and read-only source scan checked; physical Samsung connections remain unverified.


2026-12-03 A1A6 item10: Now Bar/live activity and bottom status capsule each have independent follow/all/primary/specific-display settings. Component-only monitor hosts preserve dock selection and reserve no work area.27 isolated checks per channel plus beta edge/settings/localization regression passed; physical second-display transfer unverified.


2026-12-03 A1A6 additional item1: optional far-left bottom dock, centred live activity group, collision-aware app overflow. Top/side/Dex preserved;18 isolated checks per channel pass and local beta applied.


2026-12-03 A1A6 additional item2: new default reference Now Bar with classic setting, final owner-refined164x44DIP capsule, circular art, short title centred above play, long-title clipping beyond next toward the right edge, and playing-only lower waves. Folded thumbnail expands; expanded art/title opens the media app.35 isolated checks per channel passed and final local beta applied.


2026-12-03 final follow-up: left-aligned apps reserve only actual media/chip width and one12DIP gap, using spare space until another icon would collide (32-case alignment checks both channels). Settled Now Bar hosts release their expanded transparent canvas; endpoint/text resources are reused and duplicate loading timers suppressed. Expanded-hide/reopen and component-only fullscreen lifecycle are covered. Final8-mode affected regression passed per channel, in addition to the preceding21-mode matrix. Final battery-power Used samples: beta120.11 frame ticks/s,1.3261% CPU; stable119.89,1.2898%, main+guard/16 logical CPUs. Actual battery endurance, physical second-display/mixed-DPI transfer and live Samsung connect/disconnect remain unmeasured. No new release published.


2026-12-03 next owner item1: external-display work-area re-negotiation and display/DPI lifecycle corrected.18-case injected checks per channel and real installed2560x1440 work area204px to68px verified, including six owned message repetitions. Physical future hotplug/mixed-DPI verification remains unreached.


2026-12-03 next owner item2: compact Now Bar play/next/title shifted6DIP right, preserving164x44 and long-title clip past next. Reference35/35 per channel, actual image inspected and beta applied.


2026-12-03 next owner item3: generic progress/alarm/reminder/incoming-call notification sources, actual app icon/brand colour, data-only source updates and reachable overflow cards.31 isolated checks per channel plus five affected regressions pass; beta applied. No app whitelist.64-record bound and unknown binding/private-app state limits are recorded in VALIDATION. Island presentation is still part of item7.

- 2026-12-03 Clock live controls: direct timer pause/resume/cancel and stopwatch pause/resume/lap/reset, body long press opens source, media-style window minimize/restore into visible Clock activity. Shared bottom/Island card, isolated UIA fixture verified; owner confirmed actual Clock controls normal. Reference squircle/stacked-card redesign remains item7.

- 2026-12-03 dock row length: centred/left and side app rows resize through the shared frame clock; start/plate/input follow geometry, interrupted transitions remain continuous and hidden/disabled paths release motion. DeX retains its full-width reference bar. Both-channel row12/12 and geometry regression verified.

- 2026-12-03 source output chooser: expanded Now Bar/Island output opens and returns at its own drawn card on that monitor, with natural source-sheet motion. Secondary bars pass their own origin. Weak source leases and disabled-motion cleanup verified, output17/17 per channel; stable uses plain9.5 material. Physical mixed-DPI/second-screen transition untested.

- 2026-12-03 reference squircle Island/Clock: compact black capsule, Clock square tile, time/duration/end-time and flat direct controls; overlapping headers, keyed generic sources, swipe/wheel/hold and overflow list. Shared bottom Clock card, output/flight and compact host retirement verified; final18 isolated runs across both channels passed and beta applied. Owner's subsequent camera spacing, media width, transition, NowBar wave/transport/cover and expanded squircle icon refinements are a new active stage.

- 2026-12-03 Island refinement: central camera area stays black, only media widens to180DIP; visible expand/collapse and source exchange, squircle expanded Clock icons, output-specific level glyphs and mute slashes.12 isolated final runs across both versions passed and beta applied. NowBar wave/transport/cover/motion refinements remain active separately.

- 2026-12-03 final NowBar/camera refinement completed and applied: stronger staggered unfold/fold with continuous reversal; visible ribbon gently sinks/fades on pause and resumes without a jump, previous/play/next, symmetric circular thumbnail and retained play-axis title. Island has equal mirrored camera-side regions, softly feathered title and a centred square squircle thumbnail. Final both-channel Island34/NowBar45 and linked order/output/flight/quality checks passed. Existing classic style, disabled motion, home action and stable95 feature gates preserved. Latest request has no remaining implementation queue; no publication.

- 2026-12-03 owner image clarification supersedes the centred-square media thumbnail: restored the compact Island's40x26 left-inset rounded squircle cover exactly as attached, retaining mirrored camera-side space and title feathering. Reference34/34 each channel, actual frames inspected and beta applied; source/docs committed locally.

- 2026-12-04 new desktop video stage1: UI95 finite outline-first sheet/launcher growth with continuous reversal, clipping and async-layout continuity; responsive eight-column all-apps grid, floating compact search, reference board-edit header/Done/Add and notification arrival. Final14 affected runs pass both channels (new reference-motion34 each), following30 broader r6 runs; actual frames inspected and r7 beta applied. UI85/90/100, house action, stacked Quick clock/date and persisted layouts retained. Remaining reference refinements, full release debugging/crash diagnosis, performance measurements and A1A6 publication are active; this is not the complete video/release result.

- 2026-12-04 reference stage2: content-sized Quick sheet with finite anchored resize; UI95 DeX .75 control density,26DIP status strip/34DIP popup anchor; reference Wi-Fi/Bluetooth group with existing actions.31 fresh both-channel/version runs and normal DeX60-shot session pass; beta applied. Output/Finder/overview/widget refinements and release work remain active.
- 2026-12-04 reference stage3: topbar output chooser centred at the originating media chip, narrow outer glass/dark inset, fixed player and scrollable device-specific list/current volume. Source morph/Back/settings/retirement and older routes verified in18 fresh both-channel/version runs (reference65 each), plus normal DeX60-shot session; beta applied. Remaining video/release work stays active.
- 2026-12-04 reference stage4: compact source-aligned DeX Finder, seven-column12-entry MRU, recent cards/query controls and bottom field; dense604-height all-apps with52DIP app/folder icons.20 fresh runs pass, actual frames inspected and beta applied. Owner now requests Quick/output presentation in other desktop modes and fixing clipped black output content during motion; that is the next active stage.
- 2026-12-04 stage5: shared UI95 connection/output contents for all desktop modes; fixed source-sheet density/clip and rounded black-card continuity. Beta applied after the already-started97-case reference run. Owner now defers all further testing to pre-publication.

- 2026-12-04 Island stage6: maximized/fullscreen black safe strip and centred compact Mac/squircle geometry, shared topbar reservation, event-driven lifecycle. Built/applied locally; functional tests deferred to pre-publication at the owner's explicit request. Completed stages must still be applied to this PC.
- 2026-12-04 stage7: UI95 overview source-to-card motion and reference DeX briefing/weather/clock proportions/content, preserving custom widget layouts and fullscreen metrics. Beta built/applied; functional checks intentionally deferred to the pre-publication pass. Reference implementation queue is complete; final debugging/optimization/publication remain.

- 2026-12-04 stage8 supersedes stage7 widgets: owner cancelled the redesign; original widget sizing/content restored and WidgetReference removed, while Overview motion remains. Finder/all-apps and applicable reference UI95 presentation now share all desktop modes. Undersized Quick/detail/calendar restored to original density1 (Quick/detail380DIP); compact MediaDrop alone retains.75. Beta built/applied; functional checks deferred to pre-publication. Latest correction removes fullscreen Island black fill while retaining maximized fill.

- 2026-12-04 stage9: fullscreen Island black fill removed, including full-monitor windows retaining WS_MAXIMIZE. Maximized fill and centred geometry retained. Beta built/applied; tests remain deferred to pre-publication.

- 2026-12-04 PR36: merged upstream Now Bar multi-item/stack/reorder/live-source cards, clipboard, power/input and related preferences into the current release branch, retaining newer UI95/monitor/Clock/output/lifetime requirements. Both native channels compile; beta applied. Samsung Phone and Phone Link share LivePhone with distinct package-aware icons/keys/reopening. Exact Samsung companion and Electron identities verified from the installed manifest. Functional/actual-call verification and final performance qualification remain for pre-publication; no new release uploaded.
- 2026-12-04 follow-up1: added NowBar settings consolidated into the existing Live Activities tab; Island/topbar page no longer duplicates them. Saved keys preserved; beta built/applied, functional checks deferred.

- 2026-12-04: Follow-up2 adds all custom live sources and expanded cards to both Island designs and DeX/topbar, including existing Clock/generic/recording cards and overflow selection. Beta built/applied; functional checks deferred to pre-publication.

- 2026-12-04: Follow-up3 changes the activity row to start at the available left boundary, preserving drag order and overflow. Beta built/applied; functional checks deferred to pre-publication.

- 2026-12-04: Removed the added in-track app-volume button from Quick Settings at the owner's request. Beta built/applied; functional checks deferred to pre-publication.

- 2026-12-04: Corrected normal-mode folded activity taps and unified custom expanded cards across dock, both Island designs and DeX. Beta built/applied; functional checks deferred to pre-publication.

- 2026-12-04: Added Antigravity, ChatGPT, Gemini answering and Bandizip extraction sources with shared all-mode cards; reproduced and fixed tap cancellation and added finite activity-to-activity transitions. Physical non-media tap confirmed by owner; actual new app signals remain unqualified. Beta built/applied; functional checks deferred to pre-publication.

- 2026-12-04: Follow-up5 exposes optional status-capsule input language and blue charging fill, both off by default, with no disabled-language polling. Beta built/applied; functional checks deferred to pre-publication.

- 2026-12-04: Collapsed/expanded Clock colours and squircle icons unified; ChatGPT follows actual app artwork without crop, status volume/battery spacing enlarged; Bandizip extraction activity cancelled and removed. Beta built/applied. New isolated clock-controls and flight runs passed on these exact beta bytes; compact/expanded Timer and Stopwatch captures visually inspected. Full final regression and exact-byte optimization are next.

- 2026-12-04: Expanded Timer, Stopwatch and all shared non-media activity cards fold when the original compact spot is tapped; retained controls and switching animation keep priority. Clock icon geometry is reused. Beta built/applied. New r5 exact-beta Clock view20/20 and command15/15 checks pass, including original-position folding for Timer and Stopwatch, reopening and switching. Stable also built. Full release checks now begin.

- 2026-12-04: All ongoing activities remain reachable through the NowBar overflow list and open by stable source identity, including hidden and stacked entries. Release fixtures follow the current settings/category layout and left-start row without discarding ordering or capacity coverage. Beta built/applied. r9 exact-beta live-notifications and dock-alignment pass, with the expanded generic card capture inspected. r6 independently passed preferences, options and topbar-power; they will all be rerun on the final r9 candidates.

- 2026-12-04: DeX live cards animate source replacement, rapidly follow the latest selected activity, close from the same chip and retire both hosts when concealed; media folds while the selected activity opens. Standard and Fluid styles have owned-window transition coverage. Beta built/applied. Full r9 matrix123/123 and settings/version inventories8/8 passed. Final r11 production change is limited to DeX live-card replacement;15 affected-area/version runs pass on the exact final bytes, including17 live-card assertions in beta95, stable95 and beta100. Earlier r10 also passed the live-card cases with the owner's always-on Fluid motion preference. This is incremental validation, not a claim that r11 itself reran all123 cases.

- 2026-12-05: Idle hidden panels release their drawing buffers after a four-second reuse window; reopening, control layout and animation remain covered by real frame fixtures. Beta applied. User-reported right battery charging expansion now active. Beta built/applied. r15 beta render-quality passes and reference-motion128/128 passes, with before/after-retirement Quick PNGs visually inspected. Both channels built. r15 normal Used Desktop with14 copied widgets and sample playback passes and restores owner. New recovery signature still requires a final recovery run before publication.

- 2026-12-05: Right status charge expansion fits the host and fades covered icons, including the default language-off layout, with matching expanded hit areas. Connection celebration and optional resting colours remain independent. Owner confirms physical connection animation normal on applied r16 beta. Beta built/applied. Both channels build; new dock-power fixture passes29 checks each on beta95, stable95 and beta100. Actual expansion/contraction/rest PNGs visually inspected. Owner physically reconnected the charger on this exact applied build and confirmed normal. Broader final regression and runtime on these bytes remain pending before publication.

- 2026-12-05: Final r16 exact executables have127 qualified regression cases and8 settings/version inventories, with three original condition-related failures retained and fresh repeats linked. Charger expansion physically owner-confirmed normal. Normal-session/runtime/packaging/publication remain active; no release published at this checkpoint.

- 2026-12-05: Both A1A6 exact binaries locally qualified:127 regressions,8 settings inventories,19 normal/runtime/recovery cases. Owner confirms charging expansion. Modern NowBar maintains144-ish frame ticks/s in measured copied UI95/100 workloads; classic owner style stays intact. Setup/ZIP payload identity and Defender checks pass. Publication is pending at this checkpoint; no claim of full external-app/hardware/install-flow coverage.

- 2026-12-05: Published native10.0.2 A1A6 Beta and9.5.15 A1A6 from tag source308ec2e865a6baea38ccf3f1db8659b185fdcf67 (production936f055). Stable Latest and beta prerelease flags verified.127 regressions/8 inventories/19 normal cases qualified; both package identities/Defender scans and all6 public downloaded asset hashes pass. Current owner follow-up queue is complete; limitations remain in the release notes.

- 2026-12-05: DeX compact activities use actual Clock digits, AI elapsed time and source progress/status. Local A1A7 beta built/applied (51A618B2...4A9041D); functional batch qualification remains pending. Buds and Samsung source follow-ups remain active; no new release published.

2026-12-05 follow-up2: Buds connection events and actual Samsung Buds notices share the keyed activity model across NowBar/Island/DeX, with transient expiry and duplicate-popup suppression. Local A1A7 beta34CB3715...9FEBB3E is applied; build/application only at this checkpoint, final functional and physical-device qualification pending. See HANDOFF/VALIDATION for the unexplained recovered stage1 freeze and private evidence.


- 2026-12-06 follow-up2 icon fix & follow-up3: `LiveActivityView::Icon` draws `DrawOutputBuds` model silhouettes for Buds live activities and aspect-preserving icons + real per-kind glyphs (`devices`, `quick-share`, `internet`) for Galaxy Connect, Quick Share and Samsung Browser Helper. Local `10.0.2 A1A7` beta (`E6A415C0…EDD888`) passed `--loc-test`, `--live-notifications-test` (43/43) and `--live-cards-test`; interactive PC apply and visual inspection pending owner's normal PowerShell (`Apply-VerifiedNative.ps1`).

- 2026-12-06 follow-up4: fixed search selection/hover contrast in light reference mode, wired `SearchPanel::Context` right-click app menu, deduplicated identical app names and `(x86)` twins (PowerShell/Gemini/Google), and resolved KnownFolder GUID / `AppsFolder` link / `wt.exe` elevation targets in `AppMenu` and `Dock`. Local `10.0.2 A1A7` (`6F0A7DB7…7EFD0`) passed `--loc-test`, `--recent-apps-test` (23/23), `--live-notifications-test` (43/43), and `--live-cards-test`; owner normal-PowerShell apply pending.

## Native-only Oriel features (A1B2, 2026-12-08)
Not in the C# app: dark pill live activities, island date pill with a day view, sign-in code activity, stash for dropped files, countdown/focus activity, bar widget pills (CPU/memory, weather, battery, world time, focus) on the dock and top bar, search answers (sums, timers, focus), Alt+Tab type-to-filter. Settings: Media > 라이브 액티비티 (LivePill, LiveLoginCodes, 작업표시줄 위젯, 상단 상태 표시줄 위젯, 세계 시각 도시), Island > 알약 아일랜드.
2026-12-08 follow-up: the owner rejected the restyle. The pill look (`LivePill`) and the island date pill (`IslandPill`) now default off and have no settings rows (the code stays, unreachable unless the key is written by hand); bar widgets and the stash use the existing dock and panel glass. Motions read frame by frame from the site's videos, in the existing look: rest on the Now Bar opens it and leaving folds it (`NowBarHoverOpen`, default on), content sharpens out of a blur on track change and on unfold (`ui/BlurIn`), a copied sign-in code turns green with a tick, the Alt+Tab frame slides between cards and the strip narrows or widens after typing. Not reproduced: the expanded code card with digit boxes, the pill's wallpaper colours, the calendar typing (no calendar source), search panel height morph.
2026-12-23, A1A7: Windows key, dock clicks, Alt+Tab and closing over administrator games reworked with a versioned helper. The owner updated the helper and confirmed it in a real game the same day.

2026-12-25, 10.0.0 A1A9 (native only, not in the C# app): search answers, clipboard search and keys, calendar due items, stash facts, dock mouse / wheel / Win+number / jump lists / app mute / CPU, memory and network readings, preview and Alt+Tab closing, menu keys, settings backup. Logic in `native/rust/otb_core`. Several real uses are unconfirmed, see HANDOFF.

2026-12-27, 10.0.0 A1C8 to A1D4 (native only): not a matter of parity any more; what each version added is in `docs/HANDOFF-ARCHIVE.md`, the comparison with other programs in `docs/COMPETITION.md`.
