#include "desktop/MediaFlight.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "ui/Style.h"

namespace otb {

namespace {

constexpr wchar_t kClass[] = L"OneTaskBar.Native.Flight";
constexpr UINT kPictureMessage = WM_APP + 61;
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

bool Close(const RECT& a, const RECT& b) {
    return std::abs(a.left - b.left) <= 2 && std::abs(a.top - b.top) <= 2 && std::abs(a.right - b.right) <= 2 && std::abs(a.bottom - b.bottom) <= 2;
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
    double envelope = std::min(1.0, 1.35 * std::pow(shaped, .8) * (1 - std::pow(shaped, 6)));
    double direction = dx >= 0 ? 1 : -1;
    double half = std::min(pose.width, pose.height) / 2;
    pose.radius = std::clamp(26 + (half - 26) * morph, 0.0, half);
    pose.tilt = -4 * direction * envelope;
    pose.turn = -2.5 * direction * envelope;
    pose.opacity = std::max(0.0, 1 - Smooth((shaped - .78) / .22));
    pose.defocus = .3 * envelope * envelope;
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
    Retire();
    if (instance == this) instance = nullptr;
    if (messages) DestroyWindow(messages);
}

LRESULT CALLBACK MediaFlight::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<MediaFlight*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self && message == kPictureMessage) {
        self->Accept(std::unique_ptr<Picture>(reinterpret_cast<Picture*>(l)));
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
        self->Observe(window, true);
        return;
    }
    // A picture on the way for this window would show the minimise itself.
    if (window == self->source) ++self->generation;
    if (!self->picture || self->picture->window != window || self->armed != window) return;
    RECT capsule{};
    HWND recipient = nullptr;
    if (!self->hooks.enabled() || !self->hooks.target(MonitorFromRect(&self->picture->bounds, MONITOR_DEFAULTTONEAREST), capsule, recipient)) return;
    self->windowBounds = self->picture->bounds;
    self->Begin(false, capsule, recipient);
}

void MediaFlight::Refresh() {
    if (!hooks.enabled()) {
        // A media session can report nothing for a moment as its app minimises; a flight under way finishes.
        if (!plane) Retire();
        return;
    }
    if (!plane) Observe(GetForegroundWindow(), false);
}

void MediaFlight::Observe(HWND window, bool resumed) {
    if (plane) return;
    if (!hooks.enabled()) {
        Retire();
        return;
    }
    if (picture && (!IsWindow(picture->window) || !hooks.media(picture->window))) Retire();
    if (!window || IsIconic(window) || !hooks.media(window)) {
        // Another window is in front: the picture stays for the minimise that may follow, the pulse stops.
        KillTimer(messages, kPulseTimer);
        return;
    }
    bool changed = source != window;
    source = window;
    hovering = false;
    SetTimer(messages, kPulseTimer, 250, nullptr);
    RECT bounds{};
    if (!Bounds(window, bounds)) return;
    // Media news alone does not read the screen again: only a window newly in front, or one without a picture of its
    // present place (and that at most every two seconds).
    bool stale = changed || !picture || picture->window != window || !Close(picture->bounds, bounds);
    if (resumed || (stale && GetTickCount64() - capturedAt >= 2000)) Capture(window, bounds);
}

// While the media window is in front: a fresh picture when the pointer reaches its minimise key, or after it moved.
void MediaFlight::Pulse() {
    if (plane || !source || GetForegroundWindow() != source || IsIconic(source)) {
        KillTimer(messages, kPulseTimer);
        return;
    }
    RECT bounds{};
    if (!Bounds(source, bounds)) return;
    POINT at{};
    GetCursorPos(&at);
    double dpi = std::max(96u, GetDpiForWindow(source)) / 96.0, caption = 46 * dpi;
    bool hover = at.x >= bounds.right - 3 * caption && at.x < bounds.right - 2 * caption && at.y >= bounds.top && at.y < bounds.top + 40 * dpi;
    bool moved = !picture || picture->window != source || !Close(picture->bounds, bounds);
    // A moved window's old picture must not fly.
    if (moved) Disarm();
    if ((hover && !hovering) || (moved && GetTickCount64() - capturedAt >= 2000)) Capture(source, bounds);
    hovering = hover;
}

bool MediaFlight::Grab(const RECT& area, int width, int height, std::vector<BYTE>& pixels) {
    HDC screen = GetDC(nullptr);
    if (!screen) return false;
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool taken = false;
    if (memory && bitmap) {
        HGDIOBJ old = SelectObject(memory, bitmap);
        SetStretchBltMode(memory, HALFTONE);
        taken = StretchBlt(memory, 0, 0, width, height, screen, area.left, area.top, area.right - area.left, area.bottom - area.top, SRCCOPY) != FALSE;
        GdiFlush();
        if (taken) {
            pixels.assign(static_cast<BYTE*>(bits), static_cast<BYTE*>(bits) + size_t(width) * height * 4);
            for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
        }
        SelectObject(memory, old);
    }
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return taken;
}

// Only the media window in front is read from the screen, off the UI thread; nothing is saved or sent.
void MediaFlight::Capture(HWND window, const RECT& bounds) {
    if (capturing || plane) return;
    double wide = bounds.right - bounds.left, tall = bounds.bottom - bounds.top;
    if (wide < 1 || tall < 1 || wide * tall > 24000000) return;
    capturing = true;
    capturedAt = GetTickCount64();
    auto taken = std::make_unique<Picture>();
    double scale = std::min(1.0, 3200 / std::max(wide, tall));
    taken->width = std::max(1, int(std::lround(wide * scale)));
    taken->height = std::max(1, int(std::lround(tall * scale)));
    taken->window = window;
    taken->bounds = bounds;
    taken->generation = generation;
    HWND owner = messages;
    std::thread([owner, raw = taken.release()]() {
        std::unique_ptr<Picture> picture(raw);
        if (!Grab(picture->bounds, picture->width, picture->height, picture->pixels)) picture->pixels.clear();
        if (PostMessageW(owner, kPictureMessage, 0, reinterpret_cast<LPARAM>(picture.get()))) picture.release();
    }).detach();
}

void MediaFlight::Accept(std::unique_ptr<Picture> taken) {
    capturing = false;
    RECT now{};
    if (plane || taken->pixels.empty() || taken->generation != generation || IsIconic(taken->window) ||
        GetForegroundWindow() != taken->window || !Bounds(taken->window, now) || !Close(now, taken->bounds) || !hooks.enabled())
        return;
    if (!Arm(taken->window)) return;
    picture = std::move(taken);
}

bool MediaFlight::Watch(HWND window) {
    RECT bounds{};
    if (!Bounds(window, bounds)) return false;
    auto taken = std::make_unique<Picture>();
    taken->width = bounds.right - bounds.left;
    taken->height = bounds.bottom - bounds.top;
    taken->window = window;
    taken->bounds = bounds;
    if (!Grab(bounds, taken->width, taken->height, taken->pixels) || !Arm(window)) return false;
    source = window;
    picture = std::move(taken);
    return true;
}

void MediaFlight::PrepareRestore(HWND window) {
    if (!picture || picture->window != window || armed != window || !IsIconic(window) || !hooks.enabled()) return;
    RECT capsule{};
    HWND recipient = nullptr;
    if (!hooks.target(MonitorFromRect(&picture->bounds, MONITOR_DEFAULTTONEAREST), capsule, recipient)) return;
    windowBounds = picture->bounds;
    Begin(true, capsule, recipient);
}

void MediaFlight::Begin(bool restoring, const RECT& capsule, HWND recipient) {
    if (plane) Land();
    ++generation;
    KillTimer(messages, kPulseTimer);
    restore = restoring;
    capsuleBounds = capsule;
    elapsed = held = 0;
    waiting = 2;
    double wide = windowBounds.right - windowBounds.left, tall = windowBounds.bottom - windowBounds.top;
    int room = int(std::min(96.0, std::max(wide, tall) * .08));
    UnionRect(&host, &windowBounds, &capsule);
    InflateRect(&host, room, room);
    RECT desktop{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    desktop.right = desktop.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    desktop.bottom = desktop.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    IntersectRect(&host, &host, &desktop);
    image.Reset();
    cover.Reset();
    coverSoft.Reset();
    card.Reset();
    coverPixels.clear();
    SetRectEmpty(&covered);
    if (restore) {
        // The window is still minimised: what lies behind its place covers it while it comes back, with room for the
        // shadow and frame it draws outside; the taskbar's area is left alone.
        int margin = int(std::ceil(40 * std::max(96u, GetDpiForWindow(picture->window)) / 96.0));
        covered = windowBounds;
        InflateRect(&covered, margin, margin);
        // The shadow reaches further below.
        covered.bottom += margin * 3 / 5;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromRect(&windowBounds, MONITOR_DEFAULTTONEAREST), &info);
        IntersectRect(&covered, &covered, &info.rcWork);
        IntersectRect(&covered, &covered, &host);
        if (IsRectEmpty(&covered) || !Grab(covered, covered.right - covered.left, covered.bottom - covered.top, coverPixels)) {
            SetRectEmpty(&covered);
            return;
        }
    }
    try {
        plane = std::make_unique<Surface>(L"One TaskBar · 미디어 전환", true, !restore);
    } catch (const HrError&) {
        Log("flight", "no window for the flight");
        return;
    }
    plane->OnMessage([](UINT message, WPARAM, LPARAM, LRESULT& result) {
        if (message != WM_NCHITTEST) return false;
        result = HTTRANSPARENT;
        return true;
    });
    plane->Place(host.left, host.top, host.right - host.left, host.bottom - host.top);
    if (!restore) {
        float s = plane->Scale();
        plane->SetGlassShape(D2D1::RectF(0, 0, (host.right - host.left) / s, (host.bottom - host.top) / s), 0);
        plane->SetBackdropOpacity(0);
    }
    Frame(0);
    plane->Show();
    // Below the capsule, so the window slides in under it.
    SetWindowPos(plane->Handle(), recipient ? recipient : HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    // A restore must be covered before the caller shows the window.
    if (restore) DwmFlush();
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
}

// `progress` is the share of the flight's time.
void MediaFlight::Frame(double progress) {
    if (!plane) return;
    double position = FlightPosition(progress, restore);
    FlightPose pose = FlightPose::At(windowBounds, capsuleBounds, position);
    if (!restore) plane->SetBackdropOpacity(float(pose.defocus));
    double full = windowBounds.right - windowBounds.left, high = windowBounds.bottom - windowBounds.top;
    plane->Draw([&](ID2D1DeviceContext* context) {
        D2D1_MATRIX_3X2_F base{};
        context->GetTransform(&base);
        // Everything below in device pixels from the plane's corner.
        context->SetTransform(D2D1::Matrix3x2F::Translation(base._31, base._32));
        auto properties = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
        if (restore && !IsRectEmpty(&covered)) {
            if (!cover) {
                UINT wide = covered.right - covered.left, tall = covered.bottom - covered.top;
                context->CreateBitmap(D2D1::SizeU(wide, tall), coverPixels.data(), wide * 4, properties, cover.Put());
                // A soft copy: drawn at a twelfth and stretched back.
                Com<ID2D1BitmapRenderTarget> small;
                context->CreateCompatibleRenderTarget(D2D1::SizeF(std::max(1.f, wide / 12.f), std::max(1.f, tall / 12.f)), small.Put());
                if (small && cover) {
                    small->BeginDraw();
                    D2D1_SIZE_F size = small->GetSize();
                    small->DrawBitmap(cover.Get(), D2D1::RectF(0, 0, size.width, size.height), 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    if (SUCCEEDED(small->EndDraw())) small->GetBitmap(coverSoft.Put());
                }
            }
            D2D1_RECT_F at = D2D1::RectF(float(covered.left - host.left), float(covered.top - host.top), float(covered.right - host.left),
                                         float(covered.bottom - host.top));
            if (cover) context->DrawBitmap(cover.Get(), at, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            if (coverSoft) context->DrawBitmap(coverSoft.Get(), at, float(pose.defocus), D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        if (!image && picture)
            context->CreateBitmap(D2D1::SizeU(picture->width, picture->height), picture->pixels.data(), picture->width * 4, properties, image.Put());
        // The rounded picture at this frame's size, then laid down with the tilt and turn.
        float room = float(std::ceil(std::max(full, std::max(pose.width, high))));
        float roomHigh = float(std::ceil(std::max(high, pose.height)));
        if (!card)
            context->CreateCompatibleRenderTarget(D2D1::SizeF(room * 1.06f, roomHigh * 1.06f),
                                                  D2D1::SizeU(UINT(room * 1.06f), UINT(roomHigh * 1.06f)), card.Put());
        if (!image || !card || pose.opacity <= 0) return;
        float w = float(pose.width), h = float(pose.height), r = float(pose.radius);
        Com<ID2D1BitmapBrush> brush;
        card->BeginDraw();
        card->Clear(D2D1::ColorF(0, 0, 0, 0));
        card->CreateBitmapBrush(image.Get(), brush.Put());
        if (brush) {
            brush->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            brush->SetTransform(D2D1::Matrix3x2F::Scale(w / picture->width, h / picture->height));
            card->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0, 0, w, h), r, r), brush.Get());
        }
        if (FAILED(card->EndDraw())) return;
        Com<ID2D1Bitmap> flat;
        card->GetBitmap(flat.Put());
        if (!flat) return;
        // Turned in the plane, tilted about the upright axis, seen from the distance of a 45 degree view of the host.
        double tilt = -pose.tilt * kPi / 180, turn = -pose.turn * kPi / 180;
        double distance = (host.right - host.left) / (2 * std::tan(kPi / 8));
        double cx = pose.x - host.left, cy = pose.y - host.top;
        double ct = std::cos(tilt), st = std::sin(tilt), cb = std::cos(turn), sb = std::sin(turn);
        double depth = -st / distance;
        D2D1_MATRIX_4X4_F matrix{};
        matrix._11 = float(ct * cb + cx * depth);
        matrix._12 = float(ct * sb + cy * depth);
        matrix._14 = float(depth);
        matrix._21 = float(-sb);
        matrix._22 = float(cb);
        matrix._33 = 1;
        matrix._41 = float(cx);
        matrix._42 = float(cy);
        matrix._44 = 1;
        D2D1_RECT_F to = D2D1::RectF(-w / 2, -h / 2, w / 2, h / 2), from = D2D1::RectF(0, 0, w, h);
        context->DrawBitmap(flat.Get(), &to, float(pose.opacity), D2D1_INTERPOLATION_MODE_LINEAR, &from, &matrix);
    });
    if (hooks.receive)
        hooks.receive(std::clamp(position, 0.0, 1.0),
                      POINT{(windowBounds.left + windowBounds.right) / 2, (windowBounds.top + windowBounds.bottom) / 2});
}

bool MediaFlight::Step(double seconds) {
    if (!plane) return false;
    // The clock starts once the plane has been composed, so no part of the flight is spent building it.
    if (waiting > 0) {
        --waiting;
        return true;
    }
    double duration = style::Fluid() ? (restore ? .38 : .36) : (restore ? .52 : .48);
    elapsed += seconds;
    double progress = std::min(1.0, elapsed / duration);
    Frame(progress);
    if (progress < 1) return true;
    // A restored window can still be blank for a moment (a browser paints white first): its picture stays a little.
    held += seconds;
    if (restore && held < .35) return true;
    Land();
    return false;
}

void MediaFlight::Land() {
    FrameClock::Instance().Stop(this);
    if (hooks.receive) hooks.receive(-1, POINT{});
    plane.reset();
    image.Reset();
    cover.Reset();
    coverSoft.Reset();
    card.Reset();
    coverPixels.clear();
    coverPixels.shrink_to_fit();
}

void MediaFlight::Retire() {
    if (plane) Land();
    KillTimer(messages, kPulseTimer);
    Disarm();
    picture.reset();
    source = nullptr;
    ++generation;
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
