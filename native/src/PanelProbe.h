#pragma once
#include "desktop/DesktopWidgets.h"
#include "dock/Dock.h"
#include "launcher/AppDrawer.h"
#include "launcher/DetailPanel.h"
#include "launcher/NoticeBanners.h"
#include "launcher/NoticePanel.h"
#include "launcher/NowBar.h"
#include "launcher/QuickPanel.h"
#include "launcher/SearchPanel.h"
#include "launcher/StartMenu.h"

namespace otb {
bool SaveProbeScreen(const std::wstring& path);
bool SaveProbeWindow(HWND window, const std::wstring& path);
bool SaveProbePart(HWND window, RECT client, const std::wstring& path);
bool RunNoticeTest();

// --panel-probe: opens Start and then all apps by itself and saves a screenshot of each to the data folder
// (native-panel-start.png, native-panel-drawer.png), then the search empty and with "qmfkdnwj" typed
// (native-panel-search.png, native-panel-query.png), quick settings (native-panel-quick.png, with a sample track
// native-panel-quick-media.png) and the Wi-Fi page after its scan (native-panel-wifi.png). It sends no input and connects
// nothing.
// --drop-test: the window drop previews (native-panel-drop-*.png) and a window of its own placed on the left half.
void RunDropTest();
// The fullscreen safe area on a test window of our own: which classes count, and a screenshot of the band.
void RunBandTest();
// The island with a sample track: its pill, the volume and charge moments (screenshots, no input).
void RunIslandTest();
// The fullscreen media surface with the sample track, open and folded (screenshots, no input).
bool RunReferenceTest();
bool RunFullscreenTest();
bool RunDockEdgesTest();
// --chips-test: the live activity chips beside the dock, without and with the media capsule (screenshots, no input).
void RunChipsTest();
void RunLaunchTest();
// A window of our own folds into the sample media capsule and opens out again, twice, with pauses for a recording.
bool RunFlightTest();
// The folded Now Bar alone, with and without a cover (native-panel-nowbar-ink-1.png, -2.png).
void RunNowBarInkTest();

class TopBar;
// The top status bar: at rest, with the sample track's card, and quick settings and the calendar under it.
void RunTopProbe(TopBar& top);

// --hud-test: how long the volume bar takes per level change and how many frames its arrival gets (no input).
void RunHudTest();

// --buds-test: the Galaxy Buds popup with a sample, saved as native-buds.png.
class BudsPopup;
void RunBudsProbe(BudsPopup& card);

void RunPanelProbe(StartMenu& start, AppDrawer& drawer, SearchPanel& search, QuickPanel& quick, DetailPanel& detail, NoticePanel& notice, NoticeBanners& banners, NowBar& nowBar, DesktopWidgets& widgets, Dock* dock);

}  // namespace otb
