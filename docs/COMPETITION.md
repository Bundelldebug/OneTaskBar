# One TaskBar beside paid taskbars

Owner, 2026-12-27: an endless loop with a new rule: compare with other famous paid taskbar and dock replacements and
improve until the app is good enough to be sold. This list says what they have that a paying customer would miss here,
the most noticeable first. Take the top open row, finish it, record it, go on.

Read on 2026-12-27 from the makers' pages: [Start11 v3](https://www.stardock.com/products/start11/) (about $10),
[DisplayFusion](https://www.displayfusion.com/Features/Taskbar/), [StartAllBack](https://www.startallback.com/),
[Winstep Nexus Ultimate](https://www.winstep.net/nexus.asp) (from $29.95),
[MyDockFinder](https://store.steampowered.com/app/1787090/MyDockFinder/) (5,800 won). Reviews of Start11 v3 and
ObjectDock could not be opened. A reader of
[AlternativeTo](https://alternativeto.net/news/2026/11/stardock-announces-start11-v3-with-start-menu-widgets-taskbar-grouping-and-layout-sharing/)
calls Start11 v3 "mostly cosmetics" with "many bugs", so being free of faults is itself worth money.

Added by the owner on 2026-12-27: [Smooth](https://github.com/fursonek/smooth) 0.6 (free, Rust, about 7,000 stars), the
closest one to One TaskBar: glass bar, a pill that grows into a home panel, Start, Alt+Tab, quick settings. It is under
the GPL 3: since 2026-12-27 One TaskBar is as well (the owner: it will not be sold), so its code may be used. Whatever is taken
keeps its authors' notice and is named in `THIRD_PARTY_NOTICES.txt` and at the top of the file. Its page names 25 MB of
private memory with one screen and 0.4 to 0.9 % of one core at rest; One TaskBar A1D4 has about 168 MiB and 0.7 to 0.8 % (182 MiB and 1.24 % with music).

| Gap | Who has it | State |
| --- | --- | --- |
| App names, a button for every window, combine when full or never | Start11, StartAllBack, DisplayFusion, Windows 11 | done, A1C8 (`DockCombine`) |
| Folders and files on the bar, opened as a grid; drop files into them | Start11, Nexus (Grid Stacks), MyDockFinder | done, A1C8 (`FolderPanel`) |
| Words that stay readable on glass over a bright screen | all (solid or tuned plates) | decided against: tried in A1C9 and taken back. The owner keeps the original glass, over white windows too; do not raise it again |
| Screen readers: names, roles and presses for what the bar and panels show | Windows' own taskbar; nobody advertises it | done: dock and panels A1C9 (`access.rs`), settings window A1D1 |
| The bar by keyboard alone (as Win+T, Win+B) | Windows, Nexus (hotkeys) | done: A1C9 (Win+T, Win+B, Tab), settings window A1D1 |
| High contrast | Windows | done, A1C9 (`HighContrast`, or Windows' contrast themes) |
| Several apps as one group that starts together | Start11 (workspaces), Nexus (Launch Pads) | done, A1D1 (`groups.rs`) |
| Recently closed windows and apps, opened again | Start11 ("More") | done, A1D3 (apps and folders, `closed.rs`) |
| Memory: 25 to 37 MB against our 167 to 182 MiB | Smooth | open. A1F1 limits cached public holidays to three years and avoids an extra render when selecting an adjacent month. Idle memory measured 168.46 MiB, with music 184.71 MiB in one repeat. See HANDOFF for variability. |
| A new screenshot waits a moment to be dragged, enlarged or drawn on | Smooth | partly, A1D5 adds drawing, highlighting, outlining, undo and copying to A1D4's pinned screenshot. A1D7 adds drag-out of previews and marked pins as bitmaps or virtual BMP files. A1E3 adds redo, keyboard undo and redo, fit to work area, original size and opacity reset. A1E7 adds rotations and reflections with marks and redo preserved. A1E8 adds arrows, double arrows, lines and ovals. A1E9 adds keyboard movement, centering, zoom and opacity. A1F5 adds per-mark colours, line widths, highlight strength, filled rectangles and style reset. Physical drops into third-party apps unverified. |
| A window moved by dragging its preview, also to another screen | Smooth | done, A1D3 |
| Previous, pause and next in a player's window preview | Smooth | done, A1D2 |
| "Dentist tomorrow 3 pm" typed into the calendar makes an entry | Smooth | A1D4 added search reminders. A1F3 accepts the date inside the phrase, split AM/PM, noon, midnight and Korean next-week dates. Time is title text only, without a timed alarm. |
| Pictures in the clipboard list, dragged out of it | Smooth | A1D6 adds opt-in bitmap history, preview, copy, paste and screen pinning. A1D7 adds text and image drag-out. A1E2 packs RGB losslessly, accepts 16-bit RGB555/565 and fits compressible 4K screenshots within the existing limit. A1E4 adds combined search filters for pinned entries, images, text, links, hex colors and multiline text. A1E6 adds keyboard paging, Home/End, F2 pinning and releases distant thumbnail bitmaps. A1F2 supports uncompressed indexed 1/4/8-bit DIBs and packs palettes when smaller. Third-party targets unverified. |
| An update that does not start is taken back by itself | Smooth | done, A1D4, by the setup |
| More languages (16) | Smooth | open, after the rest: 4 now |
| Dividers between pins | Start11 | done, A1D3 |
| Hide only while a window covers the bar | StartAllBack, Smooth | done, A1D2 (`cover.rs`) |
| Layouts per set of monitors | Nexus Ultimate, DisplayFusion | done, A1D4 |
| Bar settings per monitor (edge, size, hiding) | DisplayFusion | A1D8 supports per-display hide-when-covered, app names, clock format, Search and Task View. A1D9 adds seconds, Show Desktop and margins beside the bar and Start. A1E1 adds hover magnification, running dots, notification badges and charging color. A1E5 adds per-display app middle click, wheel switching, wheel volume and Start logo. Edge, size and enabling auto-hide remain global. |
| First start: choose the look and the basics in a minute | Start11 | open |
| A report the user can send after a fault, without private data | paid products in general | done, A1D3 (`report.rs`) |
| Signed setup | all | needs the owner: a certificate has to be bought |
| Trial, licence keys, a shop | all | dropped: the owner decided on 2026-12-27 that it will not be sold |

Ahead of them already: live activities, the island, search answers, quick settings, notification centre, Samsung
devices, screen tools, settings backup, four languages.
