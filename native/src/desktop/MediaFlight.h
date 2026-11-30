#pragma once
#include <windows.h>
#include <dwmapi.h>

#include <functional>
#include <memory>

namespace otb {

class Surface;

// C# MediaWindowPose.At: where the picture of the window is at `progress` from its place (0) to the capsule (1).
struct FlightPose {
    double x = 0, y = 0, width = 0, height = 0, opacity = 1;
    static FlightPose At(const RECT& window, const RECT& capsule, double progress);
};
// C# MediaFlightTiming.Position.
double FlightPosition(double elapsed, bool restoring);

// C# MediaWindowMotion, drawn with the window itself instead of a copy of the screen: while the playing app's window is
// in front a live DWM thumbnail of it is kept registered on a hidden plane; minimising it folds that thumbnail into the
// media capsule (or the island), and restoring it from this app opens it out again. The picture is the window's own, so
// nothing that lies behind or above it can show in it. Windows' own minimise animation is switched off for that window
// only meanwhile, and the change is written down so that it comes back after a crash.
class MediaFlight {
public:
    struct Hooks {
        std::function<bool()> enabled;              // the option, the UI version, motion and something playing
        std::function<bool(HWND)> media;            // whether a window belongs to the playing app
        std::function<bool(HMONITOR, RECT&, HWND&)> target;  // the capsule in screen pixels and its window
        // The capsule takes the arriving window: progress 0..1 from the window at `from`; below 0 it lets go.
        std::function<void(double progress, POINT from)> receive;
    };
    explicit MediaFlight(Hooks hooks);
    ~MediaFlight();
    MediaFlight(const MediaFlight&) = delete;
    MediaFlight& operator=(const MediaFlight&) = delete;

    // What plays, or a setting, changed.
    void Refresh();
    // Before this app restores a minimised window. True: the flight opens it out and restores it itself when it arrives.
    bool PrepareRestore(HWND window);
    bool Flying() const { return flying; }
    // --flight-test: holds `window` ready now, without it having to be in front.
    bool Watch(HWND window);
    // Gives back the window effects a process that no longer runs had switched off.
    static void Recover();

private:
    // Where the held window was seen last while it was not minimised.
    struct Seen {
        RECT bounds{};  // the frame as it is seen, in screen pixels
        RECT source{};  // that frame inside the thumbnail's own pixels
    };
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    static void CALLBACK Event(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    void Observe(HWND window);
    void Pulse();
    // Reads where the held window is now.
    void Measure();
    bool Hold(HWND window);
    void Let();
    bool Begin(bool restoring, const RECT& capsule, HWND recipient);
    void Frame(double progress);
    bool Step(double seconds);
    // Opens the window a restoring flight stands for.
    void Open();
    void Land();
    bool Arm(HWND window);
    void Disarm();

    Hooks hooks;
    HWND messages = nullptr;
    HWINEVENTHOOK foreground = nullptr, minimizing = nullptr;
    HWND armed = nullptr, held = nullptr;
    Seen seen{};
    HTHUMBNAIL thumbnail = nullptr;
    std::unique_ptr<Surface> plane;

    // The flight in progress.
    RECT host{}, windowBounds{}, capsuleBounds{};
    bool flying = false, restore = false, opening = false, opened = false;
    double elapsed = 0, settled = 0;
    int waiting = 0;
    static MediaFlight* instance;
};

}  // namespace otb
