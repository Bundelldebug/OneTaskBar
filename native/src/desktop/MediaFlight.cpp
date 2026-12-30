#include "desktop/MediaFlight.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Log.h"
#include "core/RustCore.h"
#include "activity/Activities.h"
#include "gfx/Graphics.h"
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
    return t * t * (3 - 2 * t);
}
double Mix(double a, double b, double t) { return a + (b - a) * t; }

bool Bounds(HWND window, RECT& out) {
    // The frame as it is seen, without the invisible resize borders.
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &out, sizeof(out))) && !GetWindowRect(window, &out)) return false;
    return out.right > out.left && out.bottom > out.top;
}

}  // namespace

MediaFlight* MediaFlight::instance = nullptr;

FlightShape::FlightShape(const RECT& from, const RECT& to, double time) {
    double t = std::clamp(time, 0.0, 1.0);
    double dx = (to.left + to.right) / 2.0 - (from.left + from.right) / 2.0, dy = (to.top + to.bottom) / 2.0 - (from.top + from.bottom) / 2.0;
    sideways = std::fabs(dx) > 2.5 * std::fabs(dy);
    forward = sideways ? dx >= 0 : dy >= 0;
    double a[4] = {double(from.top), double(from.bottom), double(from.left), double(from.right)};
    double b[4] = {double(to.top), double(to.bottom), double(to.left), double(to.right)};
    if (sideways) {
        std::swap(a[0], a[2]);
        std::swap(a[1], a[3]);
        std::swap(b[0], b[2]);
        std::swap(b[1], b[3]);
    }
    // First it draws back a little from its edges.
    double shrink = 1 - .12 * Smooth(t / .34);
    for (int i = 0; i < 4; i += 2) {
        double middle = (a[i] + a[i + 1]) / 2, half = (a[i + 1] - a[i]) / 2 * shrink;
        window[i] = middle - half;
        window[i + 1] = middle + half;
        capsule[i] = b[i];
        capsule[i + 1] = b[i + 1];
    }
    travel = std::clamp((t - .16) / .84, 0.0, 1.0);
    double pill = std::min(to.bottom - to.top, to.right - to.left) / 2.0;
    double round = std::min(from.bottom - from.top, from.right - from.left) * .055;
    corner = float(Mix(round * Smooth(t / .22), pill, Smooth((travel - .3) / .7)));
    opacity = float(1 - Smooth((travel - .86) / .14));
}

FlightShape::Row FlightShape::At(double along) const {
    // The edge nearest the capsule leaves first, so the sheet bends towards it.
    constexpr double delay = .46;
    double lead = forward ? along : 1 - along;
    double q = Smooth((travel - delay * (1 - lead)) / (1 - delay));
    double at = Mix(Mix(window[0], window[1], along), Mix(capsule[0], capsule[1], along), q);
    double bend = Smooth(q);
    double from = Mix(window[2], capsule[2], bend), to = Mix(window[3], capsule[3], bend);
    // A soft belly while it travels, as a sheet filled with air.
    double belly = .07 * std::sin(kPi * along) * std::sin(kPi * travel) * (to - from) / 2;
    return Row{float(at), float(from - belly), float(to + belly)};
}

double FlightPosition(double elapsed, bool restoring) {
    double x = std::clamp(elapsed, 0.0, 1.0);
    return restoring ? 1 - x : x;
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
    if (hooks.activityChanged) {
        activity::Watch(messages);
        hooks.activityChanged();
    }
    Recover();
    foreground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &MediaFlight::Event, 0, 0, WINEVENT_OUTOFCONTEXT);
    minimizing = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART, nullptr, &MediaFlight::Event, 0, 0, WINEVENT_OUTOFCONTEXT);
}

MediaFlight::~MediaFlight() {
    if (hooks.activityChanged) activity::Unwatch(messages);
    if (foreground) UnhookWinEvent(foreground);
    if (minimizing) UnhookWinEvent(minimizing);
    Let();
    if (instance == this) instance = nullptr;
    if (messages) DestroyWindow(messages);
}

LRESULT CALLBACK MediaFlight::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<MediaFlight*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self && message == activity::kChangedMessage && self->hooks.activityChanged) {
        self->hooks.activityChanged();
        self->Refresh();
        return 0;
    }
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
    if (!self->hooks.enabled() || !self->FindTarget(window, MonitorFromRect(&self->seen.bounds, MONITOR_DEFAULTTONEAREST), capsule, recipient) ||
        !self->Begin(false, capsule, recipient)) self->Let(); // No target or capture: release the DWM override immediately.
}

void MediaFlight::Refresh() {
    if (!hooks.enabled()) {
        // A media session can report nothing for a moment as its app minimises; a flight under way finishes.
        if (!flying) Let();
        return;
    }
    if (!flying) {
        RECT rect{};
        HWND owner = nullptr;
        if (held && hooks.targetForWindow &&
            !FindTarget(held, MonitorFromRect(&seen.bounds, MONITOR_DEFAULTTONEAREST), rect, owner)) Let();
        Observe(probeForeground ? probeForeground : GetForegroundWindow());
    }
}

void MediaFlight::Observe(HWND window) {
    if (flying) return;
    if (!hooks.enabled()) {
        Let();
        return;
    }
    if (held && (!IsWindow(held) || !hooks.media(held))) Let();
    if (!window || IsIconic(window) || (window != held && !hooks.media(window))) {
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
    // Open again by another way than the flight back: the picture of its folding has no use any more.
    ForgetPicture();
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
    if (hooks.targetForWindow) {
        RECT bounds{}, rect{};
        HWND owner = nullptr;
        GetWindowRect(window, &bounds);
        if (!FindTarget(window, MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST), rect, owner)) return false;
    }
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
    ForgetPicture();
    held = nullptr;
    seen = Seen{};
    plane.reset();
}

bool MediaFlight::Watch(HWND window) { return Hold(window); }

bool MediaFlight::Holds(HWND window) const {
    return held == window && armed == window && hooks.enabled() && (!IsIconic(window) || !pictures[0].pixels.empty());
}

bool MediaFlight::PrepareRestore(HWND window) {
    // The flight's own restore passes through.
    if (opening) return false;
    if (flying && restore && held == window) return true;
    if (held != window || armed != window || !IsIconic(window) || !hooks.enabled()) return false;
    RECT capsule{};
    HWND recipient = nullptr;
    if (FindTarget(window, MonitorFromRect(&seen.bounds, MONITOR_DEFAULTTONEAREST), capsule, recipient) && PrepareRestoreFrom(window, capsule, recipient))
        return true;
    Let();
    return false;
}

bool MediaFlight::PrepareRestoreFrom(HWND window, const RECT& source, HWND recipient) {
    if (opening || held != window || armed != window || !IsIconic(window) || !hooks.enabled() ||
        !hooks.media(window) || IsRectEmpty(&source) || !IsWindowVisible(recipient)) return false;
    if (flying && restore) return true;
    return Begin(true, source, recipient);
}

bool MediaFlight::FindTarget(HWND window, HMONITOR on, RECT& rect, HWND& owner) {
    return hooks.targetForWindow ? hooks.targetForWindow(window, on, rect, owner) : hooks.target(on, rect, owner);
}

// The window the picture flies in: around both places, within the desktop.
void MediaFlight::PlaceHost(const RECT& capsule) {
    UnionRect(&host, &windowBounds, &capsule);
    int room = int(std::min<LONG>(96, std::max(windowBounds.right - windowBounds.left, windowBounds.bottom - windowBounds.top) / 12));
    InflateRect(&host, room, room);
    RECT desktop{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    desktop.right = desktop.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    desktop.bottom = desktop.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    IntersectRect(&host, &host, &desktop);
    // Never cover all four edges of a monitor: Windows Shell treats a borderless full-monitor popup as a
    // fullscreen app and fires ABN_FULLSCREENAPP, hiding the bottom dock during maximized fold/restore animations.
    if (HMONITOR mon = MonitorFromRect(&windowBounds, MONITOR_DEFAULTTONEAREST)) {
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(mon, &mi)) {
            if (capsule.bottom <= mi.rcWork.bottom && windowBounds.bottom <= mi.rcWork.bottom) {
                host.bottom = std::min(host.bottom, mi.rcWork.bottom);
            }
            if (host.left <= mi.rcMonitor.left && host.top <= mi.rcMonitor.top &&
                host.right >= mi.rcMonitor.right && host.bottom >= mi.rcMonitor.bottom) {
                if (capsule.top > mi.rcMonitor.top + 4) {
                    host.top = mi.rcMonitor.top + 1;
                } else {
                    host.bottom = mi.rcMonitor.bottom - 1;
                }
            }
        }
    }
}

bool MediaFlight::Begin(bool restoring, const RECT& capsule, HWND recipient) {
    if (flying) Land();
    if (!plane || !thumbnail) return false;
    // Opening out again uses the picture taken as it folded.
    if (restoring && pictures[0].pixels.empty()) return false;
    KillTimer(messages, kPulseTimer);
    restore = restoring;
    windowBounds = seen.bounds;
    capsuleBounds = capsule;
    elapsed = settled = 0;
    waiting = 1;
    opened = false;
    PlaceHost(capsule);
    slowest = 0;
    plane->Place(host.left, host.top, host.right - host.left, host.bottom - host.top);
    if (!restoring && !Capture()) {
        Hide();
        return false;
    }
    flying = true;
    Frame(0);
    plane->Show();
    DwmFlush();
    ShowThumbnail(false);
    // Below the capsule, so the window slides in under it.
    SetWindowPos(plane->Handle(), recipient ? recipient : HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
    return true;
}

void MediaFlight::ShowThumbnail(bool visible) {
    if (!thumbnail) return;
    DWM_THUMBNAIL_PROPERTIES properties{};
    properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_OPACITY | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    properties.fSourceClientAreaOnly = FALSE;
    properties.fVisible = visible ? TRUE : FALSE;
    properties.opacity = 255;
    properties.rcDestination = RECT{seen.bounds.left - host.left, seen.bounds.top - host.top, seen.bounds.right - host.left, seen.bounds.bottom - host.top};
    properties.rcSource = seen.source;
    DwmUpdateThumbnailProperties(thumbnail, &properties);
}

void MediaFlight::ForgetPicture() {
    for (Picture& picture : pictures) picture = Picture{};
}

void MediaFlight::CopyCapturePixels(int& level) {
    const Picture& from = pictures[level - 1];
    Picture& to = pictures[level];
    to.width = std::max(1, from.width / 2);
    to.height = std::max(1, from.height / 2);
    to.pixels.resize(size_t(to.width) * to.height * 4);
    otb_mipmap_downsample_bgra(from.pixels.data(), from.width, from.height, to.pixels.data(), to.width, to.height);
}

bool MediaFlight::SetBitmapFormat(int& width, int& height) {
    ShowThumbnail(true);
    plane->Show();
    SetWindowPos(plane->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    DwmFlush();
    DwmFlush();
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr), memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool read = false;
    if (bitmap) {
        HGDIOBJ old = SelectObject(memory, bitmap);
        read = BitBlt(memory, 0, 0, width, height, screen, seen.bounds.left, seen.bounds.top, SRCCOPY) != 0;
        GdiFlush();
        if (read) {
            Picture& whole = pictures[0];
            whole.width = width;
            whole.height = height;
            whole.pixels.assign(static_cast<BYTE*>(bits), static_cast<BYTE*>(bits) + size_t(width) * height * 4);
            for (size_t i = 3; i < whole.pixels.size(); i += 4) whole.pixels[i] = 255;
        }
        SelectObject(memory, old);
        DeleteObject(bitmap);
    }
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    if (!read) return false;
    for (int level = 1; level < 4; ++level) {
        CopyCapturePixels(level);
    }
    return true;
}

bool MediaFlight::Capture() {
    // The plane is the topmost window while it is read, so nothing lies over the window's picture.
    ForgetPicture();
    int width = seen.bounds.right - seen.bounds.left, height = seen.bounds.bottom - seen.bounds.top;
    if (width < 16 || height < 16) return false;
    capturing = true;
    struct ClearCapture { bool& flag; ~ClearCapture() { flag = false; } } guard{capturing};
    plane->Draw([](ID2D1DeviceContext*) {});
    return SetBitmapFormat(width, height);
}

void MediaFlight::RenderPictureRows(auto& shape, const int& samples, auto& rows, auto& point, auto& outline, float& scale,
    ID2D1DeviceContext*& context) {
    if (shape.opacity <= 0) return;
    // Work in the plane's pixels.
    D2D1_MATRIX_3X2_F dips;
    context->GetTransform(&dips);
    context->SetTransform(D2D1::Matrix3x2F::Scale(1 / scale, 1 / scale) * dips);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outline.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                              std::clamp(shape.opacity, 0.f, 1.f)),
                       nullptr);
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    // Row by row, two pixels at a time; the outline's layer gives the smooth edge.
    int k = 0;
    for (float at = std::floor(rows[0].at); at < rows[samples].at; at += 2) {
        float middle = at + 1;
        while (k < samples - 1 && rows[k + 1].at < middle) ++k;
        float span = std::max(.001f, rows[k + 1].at - rows[k].at);
        float t = std::clamp((middle - rows[k].at) / span, 0.f, 1.f);
        float from = rows[k].from + (rows[k + 1].from - rows[k].from) * t, to = rows[k].to + (rows[k + 1].to - rows[k].to) * t;
        double v = (k + t) / samples, dv = 2.0 / span / samples;
        double squeeze = (shape.sideways ? pictures[0].height : pictures[0].width) / std::max(1.f, to - from);
        int level = squeeze >= 6 ? 3 : squeeze >= 3 ? 2 : squeeze >= 1.5 ? 1 : 0;
        const Picture& picture = pictures[level];
        if (!picture.bitmap) continue;
        float length = float(shape.sideways ? picture.width : picture.height), breadth = float(shape.sideways ? picture.height : picture.width);
        float s0 = float(std::max(0.0, v - dv / 2)) * length, s1 = float(std::min(1.0, v + dv / 2)) * length;
        D2D1_POINT_2F a = point(at, from - 3), b = point(at + 2, to + 3);
        D2D1_RECT_F destination = D2D1::RectF(a.x, a.y, b.x, b.y);
        D2D1_RECT_F source = shape.sideways ? D2D1::RectF(s0, 0, s1, breadth) : D2D1::RectF(0, s0, breadth, s1);
        context->DrawBitmap(picture.bitmap.Get(), destination, 1.f, D2D1_INTERPOLATION_MODE_LINEAR, &source);
    }
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    context->PopLayer();
    context->SetTransform(dips);
}

void MediaFlight::DrawCapturedBitmap(auto& shape, const int& samples, auto& rows, auto& point, auto& outline, float& scale,
    ID2D1DeviceContext*& context) {
    for (Picture& picture : pictures) {
        if (picture.bitmap) continue;
        D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        context->CreateBitmap(D2D1::SizeU(UINT32(picture.width), UINT32(picture.height)), picture.pixels.data(), UINT32(picture.width) * 4, properties,
                              picture.bitmap.Put());
    }
    return RenderPictureRows(shape, samples, rows, point, outline, scale, context);
}

void MediaFlight::ShapeFlightRow(auto& ended, auto& began, auto& frequency, double& time, auto& shape, const int& samples,
    auto& rows) {
    for (int k = 0; k <= samples; ++k) rows[k] = shape.At(double(k) / samples);
    float along0 = float(shape.sideways ? host.left : host.top), across0 = float(shape.sideways ? host.top : host.left);
    auto point = [&](float along, float across) {
        return shape.sideways ? D2D1::Point2F(along - along0, across - across0) : D2D1::Point2F(across - across0, along - along0);
    };

    // The smooth outline, with round corners.
    Com<ID2D1PathGeometry> outline;
    Com<ID2D1GeometrySink> sink;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(outline.Put());
    if (!outline || FAILED(outline->Open(sink.Put()))) return;
    constexpr int points = 72;
    D2D1_POINT_2F far_side[points + 1];
    for (int i = 0; i <= points; ++i) {
        double v = .5 - .5 * std::cos(kPi * i / points);
        FlightShape::Row row = shape.At(v);
        double radius = std::max(0.0, std::min<double>({shape.corner, (rows[samples].at - rows[0].at) / 2.0, (row.to - row.from) / 2.0}));
        double edge = std::min<double>(row.at - rows[0].at, rows[samples].at - row.at), inset = 0;
        if (edge < radius) inset = radius - std::sqrt(std::max(0.0, radius * radius - (radius - edge) * (radius - edge)));
        D2D1_POINT_2F near_side = point(row.at, float(row.from + inset));
        far_side[i] = point(row.at, float(row.to - inset));
        if (i == 0) sink->BeginFigure(near_side, D2D1_FIGURE_BEGIN_FILLED);
        else sink->AddLine(near_side);
    }
    for (int i = points; i >= 0; --i) sink->AddLine(far_side[i]);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close())) return;

    float scale = plane->Scale();
    plane->Draw([&](ID2D1DeviceContext* context) {
        DrawCapturedBitmap(shape, samples, rows, point, outline, scale, context);
    });
    if (hooks.receive)
        hooks.receive(Smooth(time), POINT{(windowBounds.left + windowBounds.right) / 2, (windowBounds.top + windowBounds.bottom) / 2});
    QueryPerformanceCounter(&ended);
    slowest = std::max(slowest, 1000.0 * double(ended.QuadPart - began.QuadPart) / double(frequency.QuadPart));
}

// `progress` is the share of the flight's time.
void MediaFlight::Frame(double progress) {
    if (!plane || pictures[0].pixels.empty()) return;
    LARGE_INTEGER frequency, began, ended;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&began);
    double time = FlightPosition(progress, restore);
    FlightShape shape(windowBounds, capsuleBounds, time);
    // Where each part of the window lies now, from its near end to its far end.
    constexpr int samples = 96;
    FlightShape::Row rows[samples + 1];
    return ShapeFlightRow(ended, began, frequency, time, shape, samples, rows);
}

void MediaFlight::Hide() {
    ShowThumbnail(false);
    if (plane) plane->Hide();
    // The pictures stay for the way back; their bitmaps do not.
    for (Picture& picture : pictures) picture.bitmap.Reset();
    if (restore) ForgetPicture();
}

bool MediaFlight::Step(double seconds) {
    if (!flying) return false;
    // The clock starts once the plane has been composed, so no part of the flight is spent building it.
    if (waiting > 0) {
        --waiting;
        return true;
    }
    double duration = restore ? .4 : .46;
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
    DWORD pid = 0;
    if (!held || !GetWindowThreadProcessId(held, &pid) || pid != armedPid) return;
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
    Hide();
    Log("flight", std::string(restore ? "opened" : "folded") + ", slowest frame " + std::to_string(slowest) + " ms");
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
    armedPid = pid;
    return true;
}

void MediaFlight::Disarm() {
    if (!armed) return;
    BOOL off = FALSE;
    DWORD pid = 0;
    if (GetWindowThreadProcessId(armed, &pid) && pid == armedPid) DwmSetWindowAttribute(armed, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
    armed = nullptr;
    armedPid = 0;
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
