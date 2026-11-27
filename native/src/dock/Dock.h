#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "shell/AppWindows.h"
#include "shell/Pins.h"
#include "system/WifiWatcher.h"

namespace otb {

class AudioWatcher;

// The native dock, in the One UI 9.5 Windows style: a start piece, a pill of pinned and running apps and a status
// pill (volume, battery, clock), each a squircle of live blur along the bottom of the primary display.
// Preview mode floats it just above the C# dock's reserved band so both can run; replace mode reserves the bottom
// band itself as an appbar.
class Dock {
public:
    explicit Dock(bool replace);
    ~Dock();

    // For probes: the current items and the apps pill's window.
    struct Item {
        Pin pin;
        std::vector<HWND> windows;
        bool pinned = true;
    };
    const std::vector<Item>& Items() const { return items; }
    HWND AppsWindow() const { return apps.Handle(); }
    void Refresh();

private:
    void Layout();
    void DrawStart();
    void DrawApps();
    void DrawStatus();
    bool AppsMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    bool StartMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    bool StatusMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int HitItem(int x) const;
    void Click(int index);
    void ScheduleClock();
    void Reserve(int heightPixels);

    bool replace;
    Surface start, apps, status;
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<WifiWatcher> wifi;
    WifiWatcher::State network;
    std::vector<Pin> pins;
    std::vector<Item> items;
    HWND foreground = nullptr;
    int hover = -1;
    bool tracking = false;
    UINT shellHook = 0;
    int volume = 0;
    bool muted = false;
    float appsWidth = 0;
    bool appbar = false;
    // When each app was last started from the dock (GetTickCount64), to ignore a second press while it starts.
    std::map<std::wstring, unsigned long long> launching;
    std::string loggedOrder;
};

}  // namespace otb
