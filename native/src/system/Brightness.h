#pragma once
#include <windows.h>

#include <memory>

namespace otb {

// The built-in display's brightness through WMI (root\WMI: WmiMonitorBrightness / WmiMonitorBrightnessMethods), as
// the C# shell reads it. WMI calls take tens of milliseconds, so a worker thread owns the connection: Set only records
// the latest wanted level and the worker applies it; a read result is posted to `target` as kBrightnessMessage
// (wParam = level 0..100, or -1 when the display has no software brightness).
class Brightness {
public:
    static constexpr UINT kBrightnessMessage = WM_APP + 71;
    explicit Brightness(HWND target);
    ~Brightness();
    void Refresh();
    void Set(int level);
    int Last() const;

    struct Shared;

private:
    std::shared_ptr<Shared> shared;
};

}  // namespace otb
