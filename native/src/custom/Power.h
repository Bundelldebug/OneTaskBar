#pragma once
// live power. Laptops read the battery's signed charge/discharge rate; PCs without a battery
// estimate their draw (Energy Meter sensor, else CPU load and the NVIDIA card's own reading, scaled by the maximum
// the owner entered in DesktopPowerWatts) plus the PowerCalibration offset.
#include <string>

#include "core/Json.h"

namespace otb::custom {

struct PowerPrefs {
    bool dockWatts = false;        // DockPowerWatts: the taskbar battery shows W instead of %
    bool quickWatts = false;       // QuickPowerWatts
    bool quickChargeOnly = false;  // QuickPowerChargeOnly: W only while plugged in
    bool desktopLive = true;       // DesktopPowerLive
    bool desktopChargeIcon = false;  // DesktopChargeIcon: a battery-less PC uses the charging look
    int calibration = 0;           // PowerCalibration, -300..300 W
    int transitionMs = 1000;       // ChargeTransitionMs: unplug bolt fade / number slide
};
inline PowerPrefs power;
void ReloadPower(const Json& settings);
void StopPower();

// Battery power in watts: positive charging, negative discharging; NaN when the driver does not report it.
bool CheckPowerWindow();
double BatteryFlow();
// Watts a battery-less PC draws now (calibrated), or -1 (no maximum entered or live display off).
double DesktopDraw(int maximum);
// Watts a laptop uses now: its discharge on battery; on the charger what it runs on (bypass) plus the charge going in.
double LaptopDraw(bool connected, int maximum);
// "8.4 W" / "45 W".
std::wstring PowerText(double watts);

// Quick settings battery number: 0 percent, 1 current W, 2 charging W only while plugged in.
int QuickMode();
void QuickNext();
const wchar_t* QuickLabel();
bool QuickShowsWatts(bool connected);

// The charge animation's last colours (BatteryPill.EndPhase): the resting charging pill keeps exactly these.
constexpr float kEndPhase = 0.40625f;  // (3.85 % 1.6) / 1.6

}  // namespace otb::custom
