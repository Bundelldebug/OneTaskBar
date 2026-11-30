#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <vector>

#include "core/Com.h"
#include "gfx/Graphics.h"

namespace otb {

class Surface;

// C# MediaWindowPose.At: where the picture of the window is at `progress` from its place (0) to the capsule (1).
struct FlightPose {
    double x = 0, y = 0, width = 0, height = 0, radius = 0, tilt = 0, turn = 0, opacity = 1, defocus = 0;
    static FlightPose At(const RECT& window, const RECT& capsule, double progress);
};
// C# MediaFlightTiming.Position.
double FlightPosition(double elapsed, bool restoring);

// C# MediaWindowMotion: while the playing app's window is in front a picture of it is kept ready; minimising it folds
// that picture into the media capsule (or the island), and restoring it from this app opens it out again. Windows' own
// minimise animation is switched off for that window only while a picture is ready, and the change is written down so
// that it comes back after a crash.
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
    // Before this app restores a minimised window: the picture covers its place first.
    void PrepareRestore(HWND window);
    bool Flying() const { return plane != nullptr; }
    // --flight-test: takes the picture of `window` now, without it having to be in front.
    bool Watch(HWND window);
    // Gives back the window effects a process that no longer runs had switched off.
    static void Recover();

private:
    struct Picture {
        std::vector<BYTE> pixels;  // BGRX, top down
        int width = 0, height = 0;
        HWND window = nullptr;
        RECT bounds{};
        unsigned generation = 0;
    };
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    static void CALLBACK Event(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    static bool Grab(const RECT& area, int width, int height, std::vector<BYTE>& pixels);
    // `resumed`: the window has just come to the front, so its picture is taken again.
    void Observe(HWND window, bool resumed);
    void Pulse();
    void Capture(HWND window, const RECT& bounds);
    void Accept(std::unique_ptr<Picture> taken);
    void Begin(bool restoring, const RECT& capsule, HWND recipient);
    void Frame(double progress);
    bool Step(double seconds);
    void Land();
    void Retire();
    bool Arm(HWND window);
    void Disarm();

    Hooks hooks;
    HWND messages = nullptr;
    HWINEVENTHOOK foreground = nullptr, minimizing = nullptr;
    HWND source = nullptr, armed = nullptr;
    std::unique_ptr<Picture> picture;
    unsigned generation = 0;
    bool capturing = false, hovering = false;
    ULONGLONG capturedAt = 0;

    // The flight in progress.
    std::unique_ptr<Surface> plane;
    Com<ID2D1Bitmap> image, cover, coverSoft;
    Com<ID2D1BitmapRenderTarget> card;
    RECT host{}, windowBounds{}, capsuleBounds{}, covered{};
    std::vector<BYTE> coverPixels;
    bool restore = false;
    double elapsed = 0, held = 0;
    int waiting = 0;
    static MediaFlight* instance;
};

}  // namespace otb
