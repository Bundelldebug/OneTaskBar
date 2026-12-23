#pragma once
#include <windows.h>
#include <dwmapi.h>

#include <functional>
#include <memory>
#include <vector>

#include <d2d1_1.h>

#include "core/Com.h"

namespace otb {

class Surface;

// The flying window as a soft sheet: shrinking a little with rounded corners, then bending towards the capsule with the
// near edge leading, until it is the capsule. `along` runs 0..1 down the window (across it for a capsule to the side).
struct FlightShape {
    struct Row {
        float at, from, to;  // where along the way it lies, and its two ends across, in screen pixels
    };
    FlightShape(const RECT& window, const RECT& capsule, double time);  // time 0 the window .. 1 the capsule
    Row At(double along) const;
    bool sideways = false;  // the capsule lies to the side: rows are columns
    float corner = 0;       // of the sheet's four corners
    float opacity = 1;

private:
    double window[4]{}, capsule[4]{};  // along from/to, across from/to
    double travel = 0;
    bool forward = true;  // the capsule lies further along than the window
};

// C# MediaWindowMotion, drawn with the window itself instead of a copy of the screen: while the playing app's window is
// in front a live DWM thumbnail of it is kept registered on a hidden plane; minimising it takes one picture of that
// thumbnail and bends the picture, with a smooth outline, into the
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
        std::function<bool(HWND source, HMONITOR, RECT&, HWND&)> targetForWindow;
        std::function<void()> activityChanged;  // event-driven foreground re-arm when a turn starts/ends
    };
    explicit MediaFlight(Hooks hooks);
    ~MediaFlight();
    MediaFlight(const MediaFlight&) = delete;
    MediaFlight& operator=(const MediaFlight&) = delete;

    // What plays, or a setting, changed.
    void Refresh();
    // Before this app restores a minimised window. True: the flight opens it out and restores it itself when it arrives.
    bool PrepareRestore(HWND window);
    bool PrepareRestoreFrom(HWND window, const RECT& source, HWND recipient);
    bool Holds(HWND window) const;
    bool Flying() const { return flying; }
    static bool Active() { return instance && (instance->flying || instance->capturing); }
    // --flight-test: holds `window` ready now, without it having to be in front.
    bool Watch(HWND window);
    // Gives back the window effects a process that no longer runs had switched off.
    static void Recover();

private:
    friend bool RunFlightTest();
    friend struct FlightChecks;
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
    void PlaceHost(const RECT& capsule);
    void Frame(double progress);
    void Hide();
    // Shows the thumbnail where the window was, above everything, and reads that picture back.
    bool Capture();
    void ShowThumbnail(bool visible);
    void ForgetPicture();
    bool Step(double seconds);
    // Opens the window a restoring flight stands for.
    void Open();
    void Land();
    bool Arm(HWND window);
    bool FindTarget(HWND window, HMONITOR on, RECT& rect, HWND& owner);
    void Disarm();

    Hooks hooks;
    HWND messages = nullptr;
    HWND probeForeground = nullptr; // only RunFlightTest; an isolated probe must not steal the user's focus
    HWINEVENTHOOK foreground = nullptr, minimizing = nullptr;
    HWND armed = nullptr, held = nullptr;
    DWORD armedPid = 0;
    Seen seen{};
    HTHUMBNAIL thumbnail = nullptr;
    std::unique_ptr<Surface> plane;
    // The picture of the window the flight is drawn from: whole, half, quarter and eighth size, so that a strongly
    // squeezed row does not shimmer.
    struct Picture {
        std::vector<BYTE> pixels;
        int width = 0, height = 0;
        Com<ID2D1Bitmap1> bitmap;
    };
    Picture pictures[4];
    double slowest = 0;  // the longest frame of the flight, in ms

    // The flight in progress.
    RECT host{}, windowBounds{}, capsuleBounds{};
    bool flying = false, capturing = false, restore = false, opening = false, opened = false;
    double elapsed = 0, settled = 0;
    int waiting = 0;
    static MediaFlight* instance;

    void CopyCapturePixels(int& level);
    bool SetBitmapFormat(int& width, int& height);
    void RenderPictureRows(auto& shape, const int& samples, auto& rows, auto& point, auto& outline, float& scale,
        ID2D1DeviceContext*& context);
    void DrawCapturedBitmap(auto& shape, const int& samples, auto& rows, auto& point, auto& outline, float& scale,
        ID2D1DeviceContext*& context);
    void ShapeFlightRow(auto& ended, auto& began, auto& frequency, double& time, auto& shape, const int& samples,
        auto& rows);
};

}  // namespace otb
