#include "dock/TopBar.h"
#include "gfx/FrameClock.h"
#include "core/Json.h"
#include "shell/Pins.h"
#include "ui/Style.h"

namespace otb {
void TopBar::RefreshPower(bool animate) {
    bool connected = false;
    int level = readPower ? readPower(connected) : BatteryLevel(connected);
    if (level < 0 || level > 100) {
        level = -1;
        connected = false;
    }
    if (level == batteryLevel && connected == batteryConnected)
        return;
    bool hadBattery = batteryLevel >= 0;
    bool plugged = hadBattery && !batteryConnected && connected;
    batteryLevel = level;
    batteryConnected = connected;
    if (!connected || level < 0)
        StopCharge();
    else if (animate && plugged)
        PlayCharge();
    if (parts.empty() || concealed)
        return;
    if (hadBattery != (level >= 0))
        Layout();
    else
        DrawRight();
}

void TopBar::PlayCharge() {
    if (concealed || !right->Visible() || batteryLevel < 0 || !batteryConnected || !style::Animations() ||
        !Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["ChargeAnimation"].Bool(true))
        return;
    charging = 0;
    ChargeAt(0, charge);
    FrameClock::Instance().Run(&charge, [this](double seconds) {
        if (concealed || !right->Visible() || !batteryConnected || !style::Animations()) {
            StopCharge();
            if (!concealed && right->Visible())
                DrawRight();
            return false;
        }
        charging += seconds;
        bool moving = ChargeAt(charging, charge);
        if (!moving)
            charging = -1;
        DrawRight();
        return moving;
    });
}

void TopBar::StopCharge() {
    FrameClock::Instance().Stop(&charge);
    charging = -1;
    charge = BatteryCharge{};
}
}  // namespace otb
