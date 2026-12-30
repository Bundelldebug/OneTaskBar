#pragma once
#include <functional>
#include <string>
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
    // Motion without an end of its own (the media wave, a running title, the bar of a busy app). It has the display's
    // frames like any other and stands still while every display is off.
    void RunPassive(const void* key, Step step);
    void Stop(const void* key);
    bool Running(const void* key) const {
        for (const auto& entry : steps)
            if (entry.key == key) return true;
        return false;
    }
    bool Active() const { return !steps.empty() || !later.empty(); }
    // Only decoration moves.
    bool Decoration() const;
    // Seconds until the next step is due.
    double DueIn() const;
    // Only decoration moves and no display is on: nothing is drawn until one is.
    bool Unseen() const;
    size_t Count() const { return steps.size(); }
    // Which motions run that should come to an end, for the log: the functions that started them.
    std::string Names() const;
    // One frame: advances every step by the real time since the last frame. The loop says when the display's frame began
    // (Woke): counted from there the steps stay even, whatever the messages handled before the drawing took.
    void Tick();
    void Woke();
    int Frames() const { return frames; }
    // Checks only: every frame's time since the one before and the time its steps took, in milliseconds.
    struct Sample {
        double interval, work;
        bool endless;  // only motion without an end was running before this frame
        double ended;  // Milliseconds() when its steps were done
    };
    static inline std::vector<Sample>* trace = nullptr;
    // runs `work` once at the end of this frame, after every step (one key runs once however often it is
    // asked); outside a frame it runs now. Several springs of one window then draw it once a frame, not once each.
    void Later(const void* key, std::function<void()> work);
    // The same for work asked for between frames: while something moves it waits for the coming frame's end.
    void Soon(const void* key, std::function<void()> work);
    // On a faster display, animations step at about 60 per second.
    void LimitTo60(bool value) { limited = value; }
    // True while the next step is not due yet under the limit.
    bool Early() const;
    // the app-wide animation speed (Settings > 전환과 움직임 > 애니메이션 속도). Every step's elapsed time is
    // multiplied by it, and Paced() is a clock in the same paced seconds for animations that time themselves.
    void SetPace(double value);
    double Pace() const { return pace; }
    static double Paced();
    // Real milliseconds that never stand still between two frames: GetTickCount64 goes on in steps of about 16 ms, so
    // what takes its place from it moves only 64 times a second.
    static double Milliseconds();
    // Frames a second that animations get now.
    double Rate() const;
    static unsigned long long PacedTicks() { return (unsigned long long)(Paced() * 1000); }

private:
    void Register(const void* key, Step step, bool passive);
    struct Entry {
        const void* key;
        Step step;
        unsigned serial;
        bool passive;
        bool fresh = true;  // not run yet
    };
    struct Deferred { const void* key; std::function<void()> work; };
    std::vector<Deferred> later;
    bool ticking = false, endless = false;
    unsigned serials = 0;
    std::vector<Entry> steps;
    long long last = 0, woke = 0;
    int frames = 0;
    bool limited = false;
    double pace = 1;
    double pacedBase = 0, realBase = -1;

    void AdvanceActiveSteps(std::vector<Entry>& current, const auto& frequency, double seconds);
};

// counted up by every modal loop of its own (the glass menus), which keeps the animations running; the
// stall log leaves out a message that ran one, as its length is the time the menu stayed open.
inline unsigned modalLoops = 0;

// The application's message loop. Exits when WM_QUIT arrives.
int RunMessageLoop();
// The same loop for a while (checks): frames are paced exactly as in the running app.
void RunMessagesFor(unsigned milliseconds);

}  // namespace otb
