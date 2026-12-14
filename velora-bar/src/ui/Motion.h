#pragma once
#include <algorithm>
#include <cmath>

namespace otb {

// The UI version the motions follow (style::Reload).
inline int motion_version = 95;
// Motion.Enabled (style::Reload): while off, tweens arrive at once.
inline bool motion_enabled = true;

// Official Material 3 Expressive Spring Motion Solver (https://m3.material.io/styles/motion)
// Spatial springs: Fast (0.6, 800), Default (0.8, 380), Slow (0.8, 200)
// Effects springs: Fast (1.0, 3800), Default (1.0, 1600), Slow (1.0, 800)
inline double M3ExpressiveSpring(double progress, double damping, double stiffness) {
    if (progress <= 0) return 0;
    if (progress >= 1) return 1;
    // Map normalized progress [0..1] onto natural settling time T_settle = 5.5 / (damping * sqrt(stiffness))
    const double wn = std::sqrt(stiffness);
    const double settle = 5.5 / (std::max(0.35, damping) * wn);
    const double t = progress * settle;
    if (damping >= 0.999) {
        const double e = std::exp(-wn * t);
        return 1.0 - e * (1.0 + wn * t);
    }
    const double wd = wn * std::sqrt(1.0 - damping * damping);
    const double e = std::exp(-damping * wn * t);
    return 1.0 - e * (std::cos(wd * t) + (damping * wn / wd) * std::sin(wd * t));
}

inline double SwiftPosition(double progress) {
    return M3ExpressiveSpring(progress, 0.8, 380.0);  // M3E Default Spatial
}

inline double SpringPosition(double progress, double damping) {
    if (damping >= 0.98) return M3ExpressiveSpring(progress, 1.0, 1600.0);  // M3E Default Effects
    if (damping <= 0.74) return M3ExpressiveSpring(progress, 0.6, 800.0);   // M3E Fast Spatial (bouncy expressive)
    return M3ExpressiveSpring(progress, 0.8, 380.0);                        // M3E Default Spatial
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
