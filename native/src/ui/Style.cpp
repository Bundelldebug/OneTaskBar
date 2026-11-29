#include "ui/Style.h"

#include "core/Json.h"
#include "shell/Pins.h"
#include "ui/Fluid.h"
#include "ui/Motion.h"

namespace otb {

namespace {
int version = 95;
bool animations = true;
bool numbers = false;
}  // namespace

void style::Reload() {
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    // PreferenceData: UIVersion defaults to 85.
    version = int(settings["UIVersion"].Number(85));
    // Motion.Enabled: the app's setting and Windows' own "animation effects".
    BOOL system = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &system, 0);
    animations = settings["Animations"].Bool(true) && system;
    motion_enabled = animations;
    motion_version = version;
    numbers = settings["SliderValueNumbers"].Bool(false);
    if (version >= 100) fluid::Reload(settings);
}

int style::Version() { return version; }
bool style::Glass95() { return version >= 95; }
bool style::Fluid() { return version >= 100; }
bool style::Animations() { return animations; }
bool style::ValueNumbers() { return numbers; }

}  // namespace otb
