#pragma once
#include "launcher/AppDrawer.h"
#include "launcher/QuickPanel.h"
#include "launcher/SearchPanel.h"
#include "launcher/StartMenu.h"

namespace otb {

// --panel-probe: opens Start and then all apps by itself and saves a screenshot of each to the data folder
// (native-panel-start.png, native-panel-drawer.png), then the search empty and with "qmfkdnwj" typed
// (native-panel-search.png, native-panel-query.png) and quick settings (native-panel-quick.png). It sends no input.
void RunPanelProbe(StartMenu& start, AppDrawer& drawer, SearchPanel& search, QuickPanel& quick);

}  // namespace otb
