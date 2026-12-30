#pragma once

namespace otb {

// Blocks until the next frame should be drawn. DwmFlush returns at once when nothing is pending, which turned the
// animation loop into a busy spin on one core (6,832 frames for ~1.3 s of motion in the first probe). The pacer waits
// on the compositor clock (Windows 11), otherwise sleeps one refresh interval.
class FramePacer {
public:
    static FramePacer& Instance();
    void Wait();
    // Pictures a second of the fastest display in use: the compositor's clock runs at that rate.
    double Rate();
    // The displays or their modes changed.
    void DisplaysChanged();
    const char* Method() const;

private:
    FramePacer();
    struct State;
    State* state;
};

}  // namespace otb
