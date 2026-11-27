#pragma once
#include <cmath>

namespace otb {

// A damped spring from 0 towards 1 (or any target). Integrated in fixed 1 ms sub-steps, so it moves the same at
// 60 Hz and 144 Hz. Damping 1 never overshoots; below 1 it gives a little.
class Spring {
public:
    double omega = 34;    // stiffness as angular frequency, 1/s
    double damping = .86;

    void Reset(double at) { value = at; velocity = 0; }
    void Target(double to) { target = to; }
    double Value() const { return value; }
    double Goal() const { return target; }
    bool AtRest() const { return std::fabs(value - target) < 0.0015 && std::fabs(velocity) < 0.01; }

    void Step(double seconds) {
        while (seconds > 0) {
            double dt = seconds > 0.001 ? 0.001 : seconds;
            double force = -omega * omega * (value - target) - 2 * damping * omega * velocity;
            velocity += force * dt;
            value += velocity * dt;
            seconds -= dt;
        }
        if (AtRest()) {
            value = target;
            velocity = 0;
        }
    }

private:
    double value = 0, velocity = 0, target = 1;
};

}  // namespace otb
