#include "desktop/MediaFlight.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "shell/AppWindows.h"
#include "ui/Style.h"

namespace otb {

namespace {

constexpr wchar_t kClass[] = L"OneTaskBar.Native.Flight";
constexpr UINT_PTR kPulseTimer = 1;
constexpr double kPi = 3.14159265358979323846;

std::wstring LeaseFile() { return DataFolder() + L"\\native-flight-lease.txt"; }

double Smooth(double value) {
    double t = std::clamp(value, 0.0, 1.0);
    return t * t * t * (10 + t * (-15 + 6 * t));
}

bool Bounds(HWND window, RECT& out) {
    // The frame as it is seen, without the invisible resize borders.
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &out, sizeof(out))) && !GetWindowRect(window, &out)) return false;
    return out.right > out.left && out.bottom > out.top;
}

}  // namespace

MediaFlight* MediaFlight::instance = nullptr;

FlightPose FlightPose::At(const RECT& window, const RECT& capsule, double progress) {
    double p = std::clamp(progress, -.08, 1.0), u = 1 - p, shaped = std::max(0.0, p);
    double w = window.right - window.left, h = window.bottom - window.top;
    double cw = capsule.right - capsule.left, ch = capsule.bottom - capsule.top;
    double ax = window.left + w / 2, ay = window.top + h / 2, bx = capsule.left + cw / 2, by = capsule.top + ch / 2;
    double dx = bx - ax, dy = by - ay;
    // The window slides straight to the pill.
    auto curve = [&](double a, double c1, double c2, double b) { return u * u * u * a + 3 * u * u * p * c1 + 3 * u * p * p * c2 + p * p * p * b; };
    FlightPose pose;
    pose.x = curve(ax, ax + dx * .32, bx - dx * .18, bx);
    pose.y = curve(ay, ay + dy * .32, by - dy * .18, by);
    // Cover the destination before rounding into its shape; both axes keep shrinking.
    double end = std::max(cw / w, ch / h), zoom = 1 + (end - 1) * p;
    double morph = Smooth((shaped - .16) / .84);
    pose.width = std::max(1.0, w * zoom - (w * end - cw) * morph);
    pose.height = std::max(1.0, h * zoom - (h * end - ch) * morph);
    pose.opacity = std::max(0.0, 1 - Smooth((shaped - .78) / .22));
    return pose;
}

double FlightPosition(double elapsed, bool restoring) {
    double x = std::clamp(elapsed, 0.0, 1.0);
    if (x == 0 || x == 1) return restoring ? 1 - x : x;
    if (style::Fluid()) {
        // The Fluid UI eases in and out; a restore swells a touch past its size near the end.
        double value = Smooth(x);
        if (!restoring) return value;
        double swell = .05 * std::sin(kPi * std::clamp((x - .62) / .38, 0.0, 1.0));
        return std::max(-.08, 1 - value - swell);
    }
    constexpr double stiffness = 8.5;
    double raw = 1 - (1 + stiffness * x) * std::exp(-stiffness * x), whole = 1 - (1 + stiffness) * std::exp(-stiffness);
    double spring = raw / whole;
    return restoring ? 1 - spring : spring;
}

MediaFlight::MediaFlight(Hooks value) : hooks(std::move(value)) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW window{sizeof(window)};
        window.lpfnWndProc = &MediaFlight::Procedure;
        window.hInstance = GetModuleHandleW(nullptr);
        window.lpszClassName = kClass;
        RegisterClassExW(&window);
        registered = true;
    }
    messages = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetWindowLongPtrW(messages, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    instance = this;
    Recover();
    foreground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &MediaFlight::Event, 0, 0, WINEVENT_OUTOFCONTEXT);
    minimizing = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART, nullptr, &MediaFlight::Event, 0, 0, WINEVENT_OUTOFCONTEXT);
}

MediaFlight::~MediaFlight() {
    if (foreground) UnhookWinEvent(foreground);
    if (minimizing) UnhookWinEvent(minimizing);
    Let();
    if (instance == this) instance = nullptr;
    if (messages) DestroyWindow(messages);
}

LRESULT CALLBACK MediaFlight::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<MediaFlight*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self && message == WM_TIMER && w == kPulseTimer) {
        self->Pulse();
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

void CALLBACK MediaFlight::Event(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    MediaFlight* self = instance;
    if (!self || object != OBJID_WINDOW || child != 0 || !window) return;
    if (event == EVENT_SYSTEM_FOREGROUND) {
        self->Observe(window);
        return;
    }
    if (self->held != window || self->armed != window) return;
    RECT capsule{};
    HWND recipient = nullptr;
    if (!self->hooks.enabled() || !self->hooks.target(MonitorFromRect(&self->seen.bounds, MONITOR_DEFAULTTONEAREST), capsule, recipient)) return;
    self->Begin(false, capsule, recipient);
}

void MediaFlight::Refresh() {
    if (!hooks.enabled()) {
        // A media session can report nothing for a moment as its app minimises; a flight under way finishes.
        if (!flying) Let();
        return;
    }
    if (!flying) Observe(GetForegroundWindow());
}

void MediaFlight::Observe(HWND window) {
    if (flying) return;
    if (!hooks.enabled()) {
        Let();
        return;
    }
    if (held && (!IsWindow(held) || !hooks.media(held))) Let();
    if (!window || IsIconic(window) || !hooks.media(window)) {
        // Another window is in front: the held one stays for the minimise that may follow, the pulse stops.
        KillTimer(messages, kPulseTimer);
        return;
    }
    if (Hold(window)) SetTimer(messages, kPulseTimer, 250, nullptr);
}

// While the media window is in front: its place is followed, so the flight starts and ends where it really is.
void MediaFlight::Pulse() {
    if (flying || !held || GetForegroundWindow() != held || IsIconic(held)) {
        KillTimer(messages, kPulseTimer);
        return;
    }
    Measure();
}

void MediaFlight::Measure() {
    RECT bounds{}, outer{};
    SIZE size{};
    if (!held || !thumbnail || IsIconic(held) || !Bounds(held, bounds) || !GetWindowRect(held, &outer) ||
        FAILED(DwmQueryThumbnailSourceSize(thumbnail, &size)) || size.cx <= 0 || size.cy <= 0)
        return;
    seen.bounds = bounds;
    // The thumbnail's pixels start at the window's rectangle, whose invisible borders lie outside the seen frame.
    bool whole = std::abs(size.cx - (outer.right - outer.left)) <= 2 && std::abs(size.cy - (outer.bottom - outer.top)) <= 2;
    LONG left = whole ? bounds.left - outer.left : 0, top = whole ? bounds.top - outer.top : 0;
    seen.source = RECT{left, top, left + std::min<LONG>(size.cx - left, bounds.right - bounds.left),
                       top + std::min<LONG>(size.cy - top, bounds.bottom - bounds.top)};
}

bool MediaFlight::Hold(HWND window) {
    if (held == window && thumbnail) {
        Measure();
        return armed == window;
    }
    Let();
    try {
        plane = std::make_unique<Surface>(L"One TaskBar · 미디어 전환", true);
    } catch (const HrError&) {
        Log("flight", "no window for the flight");
        return false;
    }
    plane->OnMessage([](UINT message, WPARAM, LPARAM, LRESULT& result) {
        if (message != WM_NCHITTEST) return false;
        result = HTTRANSPARENT;
        return true;
    });
    if (FAILED(DwmRegisterThumbnail(plane->Handle(), window, &thumbnail))) {
        thumbnail = nullptr;
        plane.reset();
        return false;
    }
    held = window;
    Measure();
    if (IsRectEmpty(&seen.bounds) || !Arm(window)) {
        Let();
        return false;
    }
    return true;
}

void MediaFlight::Let() {
    if (flying) Land();
    KillTimer(messages, kPulseTimer);
    Disarm();
    if (thumbnail) DwmUnregisterThumbnail(thumbnail);
    thumbnail = nullptr;
    held = nullptr;
    seen = Seen{};
    plane.reset();
}

bool MediaFlight::Watch(HWND window) { return Hold(window); }

bool MediaFlight::PrepareRestore(HWND window) {
    // The flight's own restore passes through.
    if (opening) return false;
    if (flying && restore && held == window) return true;
    if (held != window || armed != window || !IsIconic(window) || !hooks.enabled()) return false;
    RECT capsule{};
    HWND recipient = nullptr;
    if (!hooks.target(MonitorFromRect(&seen.bounds, MONITOR_DEFAULTTONEAREST), capsule, recipient)) return false;
    return Begin(true, capsule, recipient);
}

bool MediaFlight::Begin(bool restoring, const RECT& capsule, HWND recipient) {
    if (flying) Land();
    if (!plane || !thumbnail) return false;
    KillTimer(messages, kPulseTimer);
    restore = restoring;
    windowBounds = seen.bounds;
    capsuleBounds = capsule;
    elapsed = settled = 0;
    waiting = 1;
    opened = false;
    UnionRect(&host, &windowBounds, &capsule);
    int room = int(std::min<LONG>(96, std::max(windowBounds.right - windowBounds.left, windowBounds.bottom - windowBounds.top) / 12));
    InflateRect(&host, room, room);
    RECT desktop{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    desktop.right = desktop.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    desktop.bottom = desktop.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    IntersectRect(&host, &host, &desktop);
    flying = true;
    plane->Place(host.left, host.top, host.right - host.left, host.bottom - host.top);
    Frame(0);
    plane->Show();
    // Below the capsule, so the window slides in under it.
    SetWindowPos(plane->Handle(), recipient ? recipient : HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
    return true;
}

// `progress` is the share of the flight's time.
void MediaFlight::Frame(double progress) {
    if (!thumbnail) return;
    double position = FlightPosition(progress, restore);
    FlightPose pose = FlightPose::At(windowBounds, capsuleBounds, position);
    DWM_THUMBNAIL_PROPERTIES properties{};
    properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_OPACITY | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    properties.fSourceClientAreaOnly = FALSE;
    properties.fVisible = TRUE;
    properties.opacity = BYTE(std::lround(255 * std::clamp(pose.opacity, 0.0, 1.0)));
    properties.rcDestination = RECT{LONG(std::lround(pose.x - pose.width / 2)) - host.left, LONG(std::lround(pose.y - pose.height / 2)) - host.top,
                                    LONG(std::lround(pose.x + pose.width / 2)) - host.left, LONG(std::lround(pose.y + pose.height / 2)) - host.top};
    // Towards the capsule the shape widens: the window fills it, cut at the edges rather than squashed.
    double wide = seen.source.right - seen.source.left, tall = seen.source.bottom - seen.source.top;
    double aspect = std::max(.01, pose.width / std::max(1.0, pose.height));
    double cw = std::min(wide, tall * aspect), ch = std::min(tall, wide / aspect);
    double left = seen.source.left + (wide - cw) / 2, top = seen.source.top + (tall - ch) / 2;
    properties.rcSource = RECT{LONG(std::lround(left)), LONG(std::lround(top)), LONG(std::lround(left + cw)), LONG(std::lround(top + ch))};
    DwmUpdateThumbnailProperties(thumbnail, &properties);
    if (hooks.receive)
        hooks.receive(std::clamp(position, 0.0, 1.0),
                      POINT{(windowBounds.left + windowBounds.right) / 2, (windowBounds.top + windowBounds.bottom) / 2});
}

bool MediaFlight::Step(double seconds) {
    if (!flying) return false;
    // The clock starts once the plane has been composed, so no part of the flight is spent building it.
    if (waiting > 0) {
        --waiting;
        return true;
    }
    double duration = style::Fluid() ? (restore ? .38 : .36) : (restore ? .52 : .48);
    elapsed += seconds;
    double progress = std::min(1.0, elapsed / duration);
    if (!opened) Frame(progress);
    if (progress < 1) return true;
    if (restore) {
        // The window comes back under its own picture, which stays until it has drawn.
        Open();
        settled += seconds;
        if (settled < .12) return true;
    }
    Land();
    return false;
}

void MediaFlight::Open() {
    if (opened || !restore) return;
    opened = true;
    if (!held || !IsWindow(held)) return;
    opening = true;
    ActivateWindow(held);
    opening = false;
}

void MediaFlight::Land() {
    // A restore that is cut short still opens its window.
    Open();
    FrameClock::Instance().Stop(this);
    flying = false;
    if (hooks.receive) hooks.receive(-1, POINT{});
    if (thumbnail) {
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_VISIBLE;
        properties.fVisible = FALSE;
        DwmUpdateThumbnailProperties(thumbnail, &properties);
    }
    if (plane) plane->Hide();
}

bool MediaFlight::Arm(HWND window) {
    if (armed == window) return true;
    Disarm();
    DWORD pid = 0;
    if (!IsWindow(window) || !GetWindowThreadProcessId(window, &pid)) return false;
    // Written before the change, so a crash cannot leave it behind.
    FILE* file = _wfopen(LeaseFile().c_str(), L"wb");
    if (!file) return false;
    std::fprintf(file, "%lu %llu %lu\n", GetCurrentProcessId(),
                 static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(window)), pid);
    std::fclose(file);
    BOOL off = TRUE;
    if (FAILED(DwmSetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off)))) {
        _wremove(LeaseFile().c_str());
        return false;
    }
    armed = window;
    return true;
}

void MediaFlight::Disarm() {
    if (!armed) return;
    BOOL off = FALSE;
    if (IsWindow(armed)) DwmSetWindowAttribute(armed, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
    armed = nullptr;
    _wremove(LeaseFile().c_str());
}

void MediaFlight::Recover() {
    FILE* file = _wfopen(LeaseFile().c_str(), L"rb");
    if (!file) return;
    unsigned long owner = 0, pid = 0;
    unsigned long long window = 0;
    bool read = std::fscanf(file, "%lu %llu %lu", &owner, &window, &pid) == 3;
    std::fclose(file);
    if (read) {
        // Its owner still runs: the change is its own.
        if (owner != GetCurrentProcessId()) {
            if (HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, owner)) {
                bool alive = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
                CloseHandle(process);
                if (alive) return;
            }
        }
        HWND target = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(window));
        DWORD current = 0;
        BOOL off = FALSE;
        if (IsWindow(target) && GetWindowThreadProcessId(target, &current) && current == pid)
            DwmSetWindowAttribute(target, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
    }
    _wremove(LeaseFile().c_str());
}

}  // namespace otb
