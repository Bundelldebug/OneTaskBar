#pragma once
#include "dock/Dock.h"
#include "launcher/AppDrawer.h"
#include "launcher/CalendarPanel.h"
#include "launcher/DetailPanel.h"
#include "launcher/NoticeBanners.h"
#include "launcher/NoticePanel.h"
#include "launcher/NowBar.h"
#include "launcher/QuickPanel.h"
#include "launcher/SearchPanel.h"
#include "launcher/StartMenu.h"
#include "settings/SettingsWindow.h"

namespace otb {
// --panel-probe with ONETASKBAR_PROBE_MOTIONS on a data copy: walks through the app's transitions over a plain backdrop
// of its own, for a screen recording (tools/Record-Motions.ps1). It sends no input and changes no device; the scene
// times go to motion-scenes.json. Returns whether Start and its output page kept their shared place.
struct FilmCast {
    StartMenu& start;
    AppDrawer& drawer;
    SearchPanel& search;
    QuickPanel& quick;
    DetailPanel& detail;
    NoticePanel& notice;
    CalendarPanel& calendar;
    NoticeBanners& banners;
    NowBar& nowBar;
    SettingsWindow& settings;
    Dock& dock;
};
bool RunMotionFilm(const FilmCast& cast);
// Made-up live activities (a timer, a stopwatch, a countdown, a sign-in code) and many notifications at once.
void Crowd(NoticePanel& notice);
}  // namespace otb
