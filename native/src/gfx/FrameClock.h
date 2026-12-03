#pragma once
#include <functional>
#include <vector>

namespace otb {

// Runs animation steps once per composed frame, and nothing at all while nothing moves: the message loop blocks in
// GetMessage when idle and paces itself with DwmFlush (one DWM composition) while something animates. That keeps a
// laptop's CPU asleep at rest instead of ticking a timer.
class FrameClock {
public:
    // Return false from the step when the animation has settled; it is then removed.
    using Step = std::function<bool(double seconds)>;

    static FrameClock& Instance();
    // A key replaces an earlier step with the same key, so a retargeted animation never runs twice.
    void Run(const void* key, Step step);
    void Stop(const void* key);
    bool Running(const void* key) const {
        for (const auto& entry : steps)
            if (entry.key == key) return true;
        return false;
    }
    bool Active() const { return !steps.empty(); }
    // One frame: advances every step by the real time since the last frame.
    void Tick();
    int Frames() const { return frames; }
    // runs `work` once at the end of this frame, after every step (one key runs once however often it is
    // asked); outside a frame it runs now. Several springs of one window then draw it once a frame, not once each.
    void Later(const void* key, std::function<void()> work);
    // On a faster display, animations step at about 60 per second.
    void LimitTo60(bool value) { limited = value; }
    // True while the next step is not due yet under the limit.
    bool Early() const;
    // A clock in seconds at the animation speed (style::Pace), for animations that time themselves rather than
    // adding up their steps. A change of speed carries on from the time reached.
    static double Paced();
    static unsigned long long PacedTicks() { return (unsigned long long)(Paced() * 1000); }

private:
    struct Entry { const void* key; Step step; unsigned serial; };
    struct Deferred { const void* key; std::function<void()> work; };
    std::vector<Deferred> later;
    bool ticking = false;
    unsigned serials = 0;
    std::vector<Entry> steps;
    long long last = 0;
    int frames = 0;
    bool limited = false;
    double pacedAt = -1, realAt = 0, pacedWith = 1;
};

// The application's message loop. Exits when WM_QUIT arrives.
int RunMessageLoop();

}  // namespace otb
