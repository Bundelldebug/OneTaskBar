#pragma once
#include "launcher/AppDrawer.h"
#include "launcher/StartMenu.h"

namespace otb {

// --panel-probe: opens Start and then all apps by itself and saves a screenshot of each to the data folder
// (native-panel-start.png, native-panel-drawer.png). It sends no input.
void RunPanelProbe(StartMenu& start, AppDrawer& drawer);

}  // namespace otb
