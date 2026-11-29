#include "ui/Style.h"

#include <algorithm>

#include "core/Json.h"
#include "shell/Pins.h"
#include "ui/Fluid.h"
#include "ui/Motion.h"

namespace otb {

namespace {
int version = 95;
bool animations = true;
bool numbers = false;
float dockZoom = 1;
}  // namespace

void style::Reload() {
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    // PreferenceData: UIVersion defaults to 85.
    version = int(settings["UIVersion"].Number(85));
    dexStyle = version >= 95 && settings["DexDesktop"].Bool(false);
    // Motion.Enabled: the app's setting and Windows' own "animation effects".
    BOOL system = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &system, 0);
    animations = settings["Animations"].Bool(true) && system;
    motion_enabled = animations;
    motion_version = version;
    numbers = settings["SliderValueNumbers"].Bool(false);
    dockZoom = float(std::clamp(settings["DockScalePercent"].Number(100), 60.0, 140.0) / 100);
    if (version >= 100) fluid::Reload(settings);
}

int style::Version() { return version; }
bool style::Glass95() { return version >= 95; }
bool style::Fluid() { return version >= 100; }
bool style::Animations() { return animations; }
bool style::ValueNumbers() { return numbers; }
float style::DockZoom() { return dockZoom; }

}  // namespace otb
