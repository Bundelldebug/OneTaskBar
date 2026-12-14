#pragma once
#include <algorithm>
#include <cmath>

namespace otb {

// The UI version the motions follow (style::Reload).
inline int motion_version = 95;
// Motion.Enabled (style::Reload): while off, tweens arrive at once.
inline bool motion_enabled = true;

// The C# SwiftEase (One UI 9.5 sheets and cards): the biggest step first, a long soft arrival, no overshoot.
inline double SwiftPosition(double progress) {
    if (progress <= 0) return 0;
    if (progress >= 1) return 1;
    return (1 - std::exp(-7 * progress)) / (1 - std::exp(-7.0));
}

// The C# SpringEase.Position: a damped spring released from rest, stretched over a duration. 1 = no overshoot
// (Smooth), .86 Snappy, .72 Bouncy.
inline double SpringPosition(double progress, double damping) {
    if (progress <= 0) return 0;
    if (progress >= 1) return 1;
    if (damping >= 1) {
        double k = 9 * progress;
        return 1 - (1 + k) * std::exp(-k);
    }
    double decay = 7, turn = decay / damping * std::sqrt(1 - damping * damping), angle = turn * progress;
    return 1 - std::exp(-decay * progress) * (std::cos(angle) + decay / turn * std::sin(angle));
}

// WPF's KeySpline: a cubic Bezier from (0,0) to (1,1) through (x1,y1), (x2,y2); returns y for x.
inline double KeySpline(double x1, double y1, double x2, double y2, double x) {
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    auto bez = [](double a, double b, double t) { return 3 * a * (1 - t) * (1 - t) * t + 3 * b * (1 - t) * t * t + t * t * t; };
    double lo = 0, hi = 1, t = x;
    for (int i = 0; i < 40; ++i) {
        t = (lo + hi) / 2;
        if (bez(x1, x2, t) < x) lo = t;
        else hi = t;
    }
    return bez(y1, y2, t);
}

// A value easing from one number to another over a fixed time with SpringPosition.
struct Tween {
    float from = 1, to = 1;
    double duration = 0, elapsed = 0, damping = 1;
    float value = 1;
    void Start(float target, double seconds, double springDamping) {
        from = value;
        to = target;
        duration = seconds;
        elapsed = 0;
        damping = springDamping;
        if (!motion_enabled) {
            value = target;
            duration = 0;
        }
    }
    bool Moving() const { return elapsed < duration; }
    void Step(double seconds) {
        if (!Moving()) return;
        elapsed = std::min(duration, elapsed + seconds);
        value = from + (to - from) * float(SpringPosition(elapsed / duration, damping));
    }
};

// Motion.Button on any C# Paint.Button (src/Motion.cs): the whole button eases to 1.025 and 88 % opacity under the
// pointer, to .955 and 78 % while pressed (scale: Press 150 + 90 ms on Snappy; opacity: 130 ms, Smooth).
struct ButtonPress {
    Tween scale, opacity;
    void Apply(float targetScale, float targetOpacity) {
        if (motion_version >= 100) scale.Start(targetScale, .28, .78);
        else if (motion_version >= 95) scale.Start(targetScale, .24, .86);
        else scale.Start(targetScale, .15, 1);
        opacity.Start(targetOpacity, motion_version >= 100 ? .15 : .13, 1);
    }
    void Enter() { Apply(1.025f, .88f); }
    void Leave() { Apply(1, 1); }
    void Down() { Apply(.955f, .78f); }
    void Up(bool over) { Apply(over ? 1.025f : 1, over ? .88f : 1); }
    bool Moving() const { return scale.Moving() || opacity.Moving(); }
    bool AtRest() const { return !Moving() && scale.value == 1.f && opacity.value == 1.f; }
    void Step(double seconds) {
        scale.Step(seconds);
        opacity.Step(seconds);
    }
};

// Motion.Dock on one dock button (src/Motion.cs): the icon grows to 1.08 under the pointer, gives to .88 when
// pressed, springs back (Press: 140 + 90 ms, Snappy), and on a click bounces from .88 (420 ms, Bouncy) while it lifts
// 1.5 DIP and comes back down (0 -> -1.5 at 125 ms -> 0 at 360 ms on WPF key splines).
struct DockPress {
    static constexpr float kHover = 1.08f, kDown = .88f;
    Tween scale;
    ButtonPress cell;  // the button around the icon has Motion.Button as well
    float lift = 0;
    bool bouncing = false;
    double bounce = 0;
    float bounceTarget = 1;

    void Settle(float target) {
        if (bouncing) return;
        scale.Start(target, .23, .86);
    }
    void Pulse(float target) {
        if (!motion_enabled) {
            Settle(target);
            return;
        }
        bouncing = true;
        bounce = 0;
        bounceTarget = target;
        scale.value = kDown;
        scale.from = scale.to = target;
        scale.duration = scale.elapsed = 0;
    }
    bool Moving() const { return bouncing || scale.Moving() || cell.Moving(); }
    bool AtRest() const { return !Moving() && scale.value == 1.f && lift == 0 && cell.AtRest(); }
    void Enter() {
        Settle(kHover);
        cell.Enter();
    }
    void Leave() {
        Settle(1);
        cell.Leave();
    }
    void Down() {
        Settle(kDown);
        cell.Down();
    }
    // Released over the button (a click) bounces; released elsewhere settles.
    void Up(bool over, bool clicked) {
        cell.Up(over);
        if (clicked) Pulse(over ? kHover : 1);
        else Settle(over ? kHover : 1);
    }
    float Scale() const { return scale.value; }
    void Step(double seconds, bool hovered) {
        cell.Step(seconds);
        if (bouncing) {
            bounce += seconds;
            double t = bounce * 1000;
            scale.value = kDown + (bounceTarget - kDown) * float(SpringPosition(std::min(1.0, t / 420), .72));
            if (t < 125) lift = -1.5f * float(KeySpline(.15, .65, .25, 1, t / 125));
            else if (t < 360) lift = -1.5f + 1.5f * float(KeySpline(.2, .6, .25, 1, (t - 125) / 235));
            else lift = 0;
            if (t >= 420) {
                bouncing = false;
                scale.value = bounceTarget;
                lift = 0;
                Settle(hovered ? kHover : 1);
            }
            return;
        }
        scale.Step(seconds);
    }
};

}  // namespace otb
