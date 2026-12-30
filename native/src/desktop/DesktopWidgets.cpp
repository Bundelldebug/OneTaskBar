#include "ui/MediaCard.h"
#include "custom/Widgets.h"
#include <d2d1effects.h>
#include "desktop/DesktopWidgets.h"
#include "desktop/WidgetCatalog.h"
#include "desktop/WidgetHost.h"
#include "shell/DataStore.h"
#include "desktop/WidgetDisplay.h"

#include <windowsx.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"
#include "ui/Draw.h"
#include "ui/Style.h"

namespace otb {

namespace {

const wchar_t* kClass = L"OneTaskBar.Native.DesktopWidget";
constexpr UINT_PTR kTimer = 1;

bool ClassicRunning() {
    return data::CSharpRunning();
}

// DesktopWidgetNative.FindDesktop: the icon view of the desktop (inside Progman or a WorkerW).
HWND DesktopView() {
    HWND view = nullptr;
    EnumWindows(
        [](HWND window, LPARAM data) -> BOOL {
            wchar_t kind[80] = L"";
            GetClassNameW(window, kind, 80);
            if (wcscmp(kind, L"Progman") != 0 && wcscmp(kind, L"WorkerW") != 0) return TRUE;
            HWND found = FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr);
            if (!found) return TRUE;
            *reinterpret_cast<HWND*>(data) = found;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&view));
    return view;
}

// A maximized or full-screen window in front, on the monitor of `widget`.
bool CoveredBy(HWND widget) {
    HWND front = GetForegroundWindow();
    if (!front || IsIconic(front)) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(front, &process);
    if (process == GetCurrentProcessId()) return false;
    wchar_t kind[80] = L"";
    GetClassNameW(front, kind, 80);
    if (wcscmp(kind, L"Progman") == 0 || wcscmp(kind, L"WorkerW") == 0) return false;
    HMONITOR monitor = MonitorFromWindow(front, MONITOR_DEFAULTTONULL);
    if (!monitor || monitor != MonitorFromWindow(widget, MONITOR_DEFAULTTONEAREST)) return false;
    if (IsZoomed(front)) return true;
    MONITORINFO info{sizeof(info)};
    RECT area{};
    return GetMonitorInfoW(monitor, &info) && GetWindowRect(front, &area) && area.left <= info.rcMonitor.left && area.top <= info.rcMonitor.top &&
           area.right >= info.rcMonitor.right && area.bottom >= info.rcMonitor.bottom;
}

// Kinds that redraw by the clock more often than their date changes, or read the machine to do it.
bool Live(const std::wstring& family) {
    for (const wchar_t* each : {L"system", L"network", L"gauges", L"power-list", L"care", L"storage", L"clock-analog"})
        if (family == each) return true;
    return false;
}

}  // namespace

DesktopWidgets::DesktopWidgets() {}

DesktopWidgets::~DesktopWidgets() {
    Forget();
    StopWatching();
    session.reset();
    widgets.clear();
}

int DesktopWidgets::SavePictures(const std::wstring& folder) const {
    int saved = 0;
    auto* wic = Graphics::Instance().Wic();
    for (const auto& widget : widgets) {
        if (!widget->bits) continue;
        GdiFlush();
        Com<IWICBitmap> source;
        Com<IWICStream> stream;
        Com<IWICBitmapEncoder> encoder;
        Com<IWICBitmapFrameEncode> frame;
        std::wstring path = folder + L"\\native-widget-" + widget->tile.family + L".png";
        if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_NO_CAPTURE", nullptr, 0)) {
            auto name = L"native-widget-" + widget->tile.family + L".png";
            Log("probe-scene", std::string(name.begin(), name.end()));
            ++saved;
            continue;
        }
        if (SUCCEEDED(wic->CreateBitmapFromMemory(UINT(widget->pw), UINT(widget->ph), GUID_WICPixelFormat32bppPBGRA, UINT(widget->pw * 4), UINT(widget->pw * widget->ph * 4), static_cast<BYTE*>(widget->bits), source.Put())) && SUCCEEDED(wic->CreateStream(stream.Put())) &&
            SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) && SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put())) &&
            SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(frame.Put(), nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
            SUCCEEDED(frame->WriteSource(source.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()))
            ++saved;
    }
    return saved;
}

void DesktopWidgets::ReadWidgetProfile(auto& settings) {
    // WidgetMaterial.Glass / Blur / Tinted.
    glass = style::Glass95() && settings["WidgetGlass"].Bool(true);
    int percent = std::clamp(int(settings["WidgetOpacity"].Number(100)), 10, 100);
    int radius = std::clamp(int(settings["WidgetBlur"].Number(0)), 0, 40);
    opacity = percent / 100.f;
    blurRadius = glass ? std::max(26, radius) : radius;
    custom::ReloadWidgets(settings);
    int theme = custom::widgets.theme;
    bool widgetDark = theme == 2 || (theme == 0 && style::Dark());
    for (auto& screen : screens) {
        const auto profile = widgets::ReadDisplayStyle(settings, screen.id, screen.device);
        screen.enabled = profile.enabled;
        screen.glass = style::Glass95() && profile.glass;
        screen.opacity = profile.opacity / 100.f;
        screen.blurRadius = screen.glass ? std::max(26, profile.blur) : profile.blur;
        if (!screen.enabled) {
            continue;
        }
        screen.wallpaper = Wallpaper::Read(screen.bounds);
        bool tinted = screen.glass || profile.opacity < 60;
        screen.scheme = tinted && theme == 0 ? TileScheme::Tinted(screen.wallpaper.average) : TileScheme::Plain(widgetDark);
    }
    WNDCLASSEXW type{sizeof(type)};
    type.lpfnWndProc = &DesktopWidgets::Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = kClass;
    RegisterClassExW(&type);
}

bool DesktopWidgets::PrepareScreenWidgets(HWND& view, auto& slot, auto& widget) {
    // Disconnected displays retain their own layout without appearing on another monitor.
    widget->screen = FindWidgetScreen(screens, slot["Monitor"].String());
    if (!widget->tile.Known() || widget->screen < 0 || !screens[size_t(widget->screen)].enabled) {
        return true;
    }
    const WidgetScreen& screen = screens[size_t(widget->screen)];
    widget->x = float(slot["X"].Number());
    widget->y = float(slot["Y"].Number());
    widget->width = float(slot["Width"].Number(widget->tile.Width()));
    widget->height = float(slot["Height"].Number(widget->tile.Height()));
    widget->x = std::clamp(widget->x, 0.f, std::max(0.f, screen.width - widget->width));
    widget->y = std::clamp(widget->y, 0.f, std::max(0.f, screen.height - widget->height));
    Place(*widget);
    POINT at{widget->px, widget->py};
    MapWindowPoints(nullptr, view, &at, 1);
    widget->window = CreateWindowExW(WS_EX_LAYERED, kClass, L"One TaskBar · 바탕화면 위젯", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, at.x, at.y, widget->pw, widget->ph, view,
                                     nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!widget->window) {
        retryHost = true;
        Log("widgets", "window refused " + std::to_string(GetLastError()));
        return true;
    }
    SetWindowLongPtrW(widget->window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(widget.get()));
    widget->touch.Bind(widget->window);
    widget->tile.host = widget->window;
    // Above the icon list, which would otherwise take its presses.
    SetWindowPos(widget->window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (widget->tile.family == L"player" && !session) {
        // One media session for the player, owned by its window (MediaSession posts kMediaMessage there).
        session.reset(new MediaSession(widget->window));
        media = session->Read();
    }
    if (widget->tile.family == L"player") widget->tile.media = &media;
    return false;
}

void DesktopWidgets::CreateWidgetSlot(auto& settings, HWND& view) {
    // A first run shows the default arrangement.
    if (GetFileAttributesW((LegacyDataFolder() + L"\\desktop-widgets.json").c_str()) == INVALID_FILE_ATTRIBUTES && data::Writable()) WriteDefault();
    Json slots = Json::ReadFile(LegacyDataFolder() + L"\\desktop-widgets.json");
    int arriving = 0;
    for (const auto& slot : slots.Items()) {
        std::wstring key = slot["Key"].String();
        size_t colon = key.find(L':');
        if (colon == std::wstring::npos || key.size() < colon + 4) continue;
        auto widget = std::make_unique<Widget>();
        widget->owner = this;
        widget->id = slot["Id"].String();
        widget->bare = slot["Bare"].Bool(false);
        widget->tile.family = key.substr(0, colon);
        widget->tile.columns = key[colon + 1] - L'0';
        widget->tile.rows = key[colon + 3] - L'0';
        widget->tile.squircle = settings["SquircleIcons"].Bool(false);
        widget->color = slot["Color"].String();
        widget->open = slot["Open"].String();
        widget->selected = chosen.count(widget->id) != 0;
        if (PrepareScreenWidgets(view, slot, widget)) continue;
        widget->tile.action = [this](int id) { Act(id); };
        // A widget not shown before arrives, one after another.
        bool arrives = seen.insert(widget->id).second && style::Fluid() && style::Animations() && !style::Light() && !beside;
        if (arrives) {
            widget->appear = 0;
            widget->delay = .07f * float(arriving++);
        }
        Paint(*widget);
        if (arrives) Animate(*widget);
        widgets.push_back(std::move(widget));
    }
    if (!widgets.empty() && !beside) WatchDesktop();
    Log("widgets", "shown " + std::to_string(widgets.size()));
}

void DesktopWidgets::Start(bool probing) {
    retryHost = false;
    beside = probing;
    if (!beside && ClassicRunning()) return;
    // The C# settings: DesktopWidgets on; the widgets of the primary monitor from desktop-widgets.json.
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    if (!settings["DesktopWidgets"].Bool(false)) return;
    HWND view = DesktopView();
    if (!view) {
        retryHost = true;
        Log("widgets", "no desktop view");
        return;
    }
    screens = ReadWidgetScreens();
    if (screens.empty()) {
        retryHost = true;
        return;
    }
    ReadWidgetProfile(settings);
    CreateWidgetSlot(settings, view);
}

// AppBar registration often broadcasts the work area we already used at startup.
void DesktopWidgets::RefreshDisplays(bool force) {
    if (!force && !screens.empty() && !retryHost) {
        const auto next = ReadWidgetScreens();
        const bool same = next.size() == screens.size() &&
            std::equal(next.begin(), next.end(), screens.begin(), [](const auto& a, const auto& b) {
                return a.id == b.id && a.device == b.device && a.scale == b.scale &&
                       EqualRect(&a.bounds, &b.bounds) && EqualRect(&a.work, &b.work);
            });
        if (same) {
            MaintainHost();
            return;
        }
    }
    Rebuild();
}

// Explorer can recreate the desktop independently of display notifications.
void DesktopWidgets::MaintainHost() {
    if (beside || (widgets.empty() && !retryHost)) return;
    for (const auto& widget : widgets)
        if (widget->held || widget->dragging) return;
    HWND view = widgets.empty() ? nullptr : GetParent(widgets.front()->window);
    if (retryHost || !view) {
        if (DesktopView()) Rebuild();
        return;
    }
    for (const auto& widget : widgets) {
        HWND child = widget->window;
        if (!child || GetParent(child) != view || GetWindowLongPtrW(child, GWLP_USERDATA) != reinterpret_cast<LONG_PTR>(widget.get())) {
            Rebuild();
            return;
        }
        if (widget->retryDrawing) continue;
        RECT actual{};
        if (!GetWindowRect(child, &actual)) continue;
        bool moved = actual.left != widget->px || actual.top != widget->py;
        if (!moved && (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE)) continue;
        POINT at{widget->px, widget->py};
        MapWindowPoints(nullptr, view, &at, 1);
        SetWindowPos(child, HWND_TOP, at.x, at.y, widget->pw, widget->ph, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

// The widget's pixels from its place on its monitor.
void DesktopWidgets::Place(Widget& widget) const {
    const WidgetScreen& screen = screens[size_t(widget.screen)];
    widget.px = screen.work.left + int(std::lround(widget.x * screen.scale));
    widget.py = screen.work.top + int(std::lround(widget.y * screen.scale));
    widget.pw = int(std::lround(widget.width * screen.scale));
    widget.ph = int(std::lround(widget.height * screen.scale));
}

// A click: Ctrl adds to the selection; a click while widgets are selected only lets them go; a tile's own key does its
// job; anywhere else opens the widget's app.
void DesktopWidgets::Click(Widget& widget, POINT at) {
    if (GetAsyncKeyState(VK_CONTROL) < 0) {
        Select(widget, !widget.selected);
        return;
    }
    if (!Selection().empty()) {
        ClearSelection();
        return;
    }
    // The tile's design units are inside the scaled card.
    float s = screens[size_t(widget.screen)].scale;
    float x = (at.x / s - widget.tileX) / widget.tileScale, y = (at.y / s - widget.tileY) / widget.tileScale;
    for (const auto& spot : widget.tile.spots)
        if (x >= spot.rect.left && x < spot.rect.right && y >= spot.rect.top && y < spot.rect.bottom) {
            if (widget.tile.Press(spot.id)) {
                if (style::Fluid() && style::Animations() && !style::Light()) widget.sweep = 0;
                Paint(widget);
                Animate(widget);
            }
            return;
        }
    // Favourite apps open from their icons, search from its tile; the space around them does nothing.
    if (widget.tile.family == L"apps" || widget.tile.family == L"search") return;
    // A double click opens once.
    ULONGLONG now = GetTickCount64();
    if (now - widget.opened < 800) return;
    widget.opened = now;
    // The player opens what is playing, unless another app was chosen for it.
    if (widget.tile.family == L"player" && widget.open.empty() && media.active && !media.appId.empty()) MediaCard::OpenApp(media.appId);
    else widgets::Launch(widgets::Target(widget.tile.family, widget.open));
}

void DesktopWidgets::Act(int id) {
    // The player keys go to the media session; its cover brings the playing app forward (C# OpenMediaApplication);
    // the search tile opens the native search.
    if (id == WidgetTile::kAskPrevious && session) session->Previous();
    else if (id == WidgetTile::kAskPlay && session) session->PlayPause();
    else if (id == WidgetTile::kAskNext && session) session->Next();
    else if (id == WidgetTile::kAskApp && !media.appId.empty()) MediaCard::OpenApp(media.appId);
    else if (id == WidgetTile::kAskSearch && openSearch) openSearch();
}

void DesktopWidgets::HandleWidgetTimer(auto& widget) {
    if (!widget->held) return;
    POINT now;
    input::PointerPosition(&now);
    int dx = now.x - widget->grabbed.x, dy = now.y - widget->grabbed.y;
    DesktopWidgets* owner = widget->owner;
    if (!widget->dragging && (std::abs(dx) > 6 || std::abs(dy) > 6)) {
        widget->dragging = data::Writable();
        if (widget->dragging) {
            owner->Press(*widget, false);
            if (!widget->selected) owner->ClearSelection();
        }
    }
    if (!widget->dragging) return;
    POINT corner{widget->startPixel.x + dx, widget->startPixel.y + dy};
    if (widget->selected && owner->Selection().size() > 1) owner->DragGroup(*widget, corner, now);
    else owner->DragTo(*widget, corner, now);
    return;
}

void DesktopWidgets::UpdateWidgetVisibility(HWND& window, auto& widget) {
    MSG pending;
    while (PeekMessageW(&pending, window, MediaSession::kMediaMessage, MediaSession::kMediaMessage, PM_REMOVE)) {}
    DesktopWidgets* owner = widget->owner;
    if (owner->session) {
        MediaSession::State next = owner->session->Read();
        // The player shows no position: only a change in what it does show is drawn.
        const MediaSession::State& shown = owner->media;
        bool same = next.active == shown.active && next.playing == shown.playing && next.title == shown.title && next.artist == shown.artist &&
                    next.appId == shown.appId && next.cover.Get() == shown.cover.Get();
        owner->media = std::move(next);
        if (same) return;
    }
    for (const auto& each : owner->widgets)
        if (each->tile.family == L"player") owner->Paint(*each);
    return;
}

void DesktopWidgets::HandleWidgetPointer(HWND& window, LPARAM& lParam, auto& widget) {
    bool dragged = widget->dragging, held = widget->held;
    DesktopWidgets* owner = widget->owner;
    widget->held = widget->dragging = false;
    if (GetCapture() == window) ReleaseCapture();
    if (held) owner->Press(*widget, false);
    if (dragged) {
        if (widget->selected && owner->Selection().size() > 1) owner->DropGroup();
        else owner->Drop(*widget);
        return;
    }
    if (held) owner->Click(*widget, POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
    return;
}

void DesktopWidgets::UpdateWidgetPress(HWND& window, auto& widget) {
    // Nobody sees a covered widget: a live one looks again later instead of drawing.
    if (!widget->retryDrawing && Live(widget->tile.family) && (widget->owner->assumeCovered || CoveredBy(window))) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        SetTimer(window, kTimer, widget->tile.NextChange(now), nullptr);
        return;
    }
    widget->owner->Paint(*widget);
    return;
}

void DesktopWidgets::HandleWidgetDrag(HWND& window, auto& widget) {
    input::PointerPosition(&widget->grabbed);
    widget->startPixel = POINT{widget->px, widget->py};
    widget->held = true;
    widget->dragging = false;
    SetCapture(window);
    // The others keep their places relative to the one grabbed.
    for (Widget* each : widget->owner->Selection()) each->groupStart = POINT{each->px, each->py};
    widget->owner->Press(*widget, true);
    return;
}

void DesktopWidgets::ReleaseWidgetPress(auto& widget) {
    bool cancelled = widget->held && widget->dragging, held = widget->held;
    widget->held = widget->dragging = false;
    if (held) widget->owner->Press(*widget, false);
    // Only button-up commits a move. Capture loss can mean sleep or Explorer teardown.
    if (cancelled) widget->owner->RebuildSoon();
    return;
}

std::optional<LRESULT> DesktopWidgets::HandleWidgetEvents(UINT& message, HWND& window, WPARAM& wParam, auto& widget) {
    switch (message) {
    case WM_TIMER:
        if (wParam == kTimer) {
            UpdateWidgetPress(window, widget);
            return 0;
        }
        break;
    case WidgetTile::kRefresh:
        widget->owner->Paint(*widget);
        return 0;
    case MediaSession::kMediaMessage: {
        UpdateWidgetVisibility(window, widget);
        return 0;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_LBUTTONDOWN: {
        HandleWidgetDrag(window, widget);
        return 0;
    }
    case WM_MOUSEMOVE: {
        HandleWidgetTimer(widget);
        return 0;
    }
    case WM_CAPTURECHANGED: {
        ReleaseWidgetPress(widget);
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (widget->tile.Scroll(GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA)) widget->owner->Paint(*widget);
        return 0;
    }
    return std::nullopt;
}

LRESULT CALLBACK DesktopWidgets::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* widget = reinterpret_cast<Widget*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!widget) return DefWindowProcW(window, message, w, l);
    if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        widget->window = nullptr;
        widget->held = widget->dragging = false;
        return DefWindowProcW(window, message, w, l);
    }
    if (widget->touch.Message(message, w, l))
        return 0;
    if (auto handled = HandleWidgetEvents(message, window, w, widget)) return *handled;
    switch (message) {
    case WM_RBUTTONUP:
        if (widget->selected && widget->owner->Selection().size() > 1) widget->owner->GroupMenu();
        else {
            widget->owner->ClearSelection();
            widget->owner->Menu(*widget);
        }
        return 0;
    case WM_LBUTTONUP: {
        HandleWidgetPointer(window, l, widget);
        return 0;
    }
    case WM_DESTROY:
        break;
    default:
        break;
    }
    return DefWindowProcW(window, message, w, l);
}

}  // namespace otb
