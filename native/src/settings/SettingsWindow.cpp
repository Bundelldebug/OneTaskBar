#include "settings/SettingsWindow.h"
#include "gfx/Colours.h"

#include <imm.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <memory>

#include "core/Log.h"
#include "desktop/WidgetDisplay.h"
#include "shell/Pins.h"
#include "search/SearchText.h"
#include "gfx/FrameClock.h"
#include "settings/SettingsArt.h"
#include "settings/SettingsLayout.h"
#include "ui/Loc.h"
#include "ui/Draw.h"
#include "ui/Access.h"
#include "ui/Glyphs.h"
#include "ui/FluidLook.h"
#include "ui/Style.h"
#include "system/SoftwareUpdate.h"

namespace otb {

using namespace settings;
using namespace settings::layout;

namespace {

bool SystemDark() {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD,
                 nullptr, &light, &size);
    return light == 0;
}

void PushOpacity(ID2D1DeviceContext* context, float opacity) {
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity),
                       nullptr);
}

}  // namespace

SettingsWindow::SettingsWindow() : surface(L"One TaskBar 설정", false, true) {
    postGate->handle = surface.Handle();
    // A separate top-level app window: appears on the taskbar/Alt+Tab and can be minimized while staying borderless.
    LONG_PTR exStyle = GetWindowLongPtrW(surface.Handle(), GWL_EXSTYLE);
    SetWindowLongPtrW(surface.Handle(), GWL_EXSTYLE, (exStyle & ~LONG_PTR(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW)) | WS_EX_APPWINDOW);
    LONG_PTR winStyle = GetWindowLongPtrW(surface.Handle(), GWL_STYLE);
    SetWindowLongPtrW(surface.Handle(), GWL_STYLE, winStyle | WS_MINIMIZEBOX | WS_SYSMENU);
    SetWindowPos(surface.Handle(), nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (HICON bigIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED)))
        SendMessageW(surface.Handle(), WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon));
    if (HICON smallIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED)))
        SendMessageW(surface.Handle(), WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    OfferAccess();
    surface.TouchScroll([this] { return dragging ? input::TouchScroll::None : input::TouchScroll::Pixels; });
    search.changed = [this] { Search(); };
    search.redraw = [this] { Render(); };
    host.changed = [this](const std::string& key) {
        Log("settings", "changed " + key);
        if (changed) changed(key);
        style::Reload();
        RefreshAppearance();
        RebuildSearchIndex();
        RefreshMatches();
        Animate();
        // If a layout/language change pushed the focused control out of view, scroll down briefly to keep it reachable.
        if (keyed.first && !view.combo && pageScroll.value < pageExtent) {
            const float saved = pageScroll.value;
            auto hasKeyed = [this] {
                const auto stops = Stops();
                return std::any_of(stops.begin(), stops.end(), [this](const Spot* spot) { return spot->key == keyed; });
            };
            if (!hasKeyed()) {
                for (int step = 0; step < 6 && ScrollPage(160.f); ++step)
                    if (hasKeyed()) break;
                if (!hasKeyed()) ScrollPage(saved - pageScroll.value);
            }
        }
    };
    host.action = [this](const std::string& name, int value) { return action ? action(name, value) : std::wstring(); };
    host.state = [this](const std::string& name) { return state && state(name); };
    host.place = [this](const std::wstring& text, std::function<void(const std::wstring&)> done) {
        if (place) place(text, std::move(done));
    };
    host.update = [this](bool betas, std::function<void(const std::wstring&)> done) {
        if (update) update(betas, std::move(done));
    };
    host.install = [this](std::function<void(const std::wstring&, bool)> report) {
        if (install) install(std::move(report));
    };
}

SettingsWindow::~SettingsWindow() {
    {
        std::lock_guard<std::mutex> lock(postGate->mutex);
        postGate->handle = nullptr;
    }
    FrameClock::Instance().Stop(this);
    KillTimer(surface.Handle(), kBlink);
    surface.OnMessage({});
    surface.Hide();
    paintCache.Clear();
    MSG pending;
    while (PeekMessageW(&pending, surface.Handle(), kWorkMessage, kWorkMessage, PM_REMOVE))
        delete reinterpret_cast<std::function<void()>*>(pending.lParam);
}

void SettingsWindow::RestorePageScroll() {
    Context context;
    context.prefs = &prefs;
    context.host = &host;
    context.status = [this](const std::wstring& text) {
        status = text;
        Render();
    };
    context.refresh = [this] { Render(); };
    context.window = [this] { return surface.Handle(); };
    focused = nullptr;
    view = ViewState{};
    keyed = Key{nullptr, 0};
    view.arrival = style::Fluid() && style::Animations() ? 0 : 2;
    opening = style::Animations() ? 0 : 1;
    closing = -1;
    shownOpacity = -1;
    spots.clear();
    sections = BuildSections(context);
    query.clear();
    versionPreview = false;
    RebuildSearchIndex();
    RefreshMatches();
    search.Focus(surface.Handle(), false);
    search.SetText(L"");
    page = 0;
    sectionScroll.assign(sections.size(), 0);
    previous = -1;
    pageScroll = Tween{};
    pageScroll.value = pageScroll.from = pageScroll.to = 0;
    listScroll = pageScroll;
    maximized = false;
    resizeEdge = 0;
    LoadSavedSize();
    Place();
    preparing = true;
    Render();
    preparing = false;
    surface.Show();
}

void SettingsWindow::Open() {
    style::Reload();
    prefs.Load();
    RefreshAppearance();
    status.clear();
    if (!surface.Visible()) {
        RestorePageScroll();
    } else if (IsIconic(surface.Handle())) {
        ShowWindow(surface.Handle(), SW_RESTORE);
    }
    closing = -1;
    SetWindowPos(surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(surface.Handle());
    if (visibilityChanged) visibilityChanged();
    Animate();
}

void SettingsWindow::Reload() {
    if (!surface.Visible()) return;
    style::Reload();
    prefs.Load();
    RefreshAppearance();
    RebuildSearchIndex();
    RefreshMatches();
    Animate();
}

void SettingsWindow::RefreshAppearance() {
    int theme = prefs.Int("UITheme", 0);
    palette = PaletteFor(theme == 2 || (theme == 0 && SystemDark()));
    if (style::Fluid()) {
        palette.surface = style::Day() ? Rgb(colour::kSettingsFluidSurface, .88f) : Rgb(colour::kSettingsFluidDarkSurface, .9f);
        palette.card = fluid_look::Card();
        palette.text = fluid_look::Ink();
        palette.muted = fluid_look::Faded();
        palette.stroke = style::Day() ? Rgb(colour::kSettingsFluidStroke, .18f) : Rgb(colour::kSettingsFluidDarkStroke, .18f);
        palette.accentLight = style::Day() ? Rgb(colour::kSettingsFluidTint, .9f) : Rgb(colour::kSettingsFluidDarkTint, .3f);
    }
    plateDirty = true;
}

std::function<void(std::function<void()>)> SettingsWindow::Poster() const {
    return [gate = postGate](std::function<void()> work) {
        std::lock_guard<std::mutex> lock(gate->mutex);
        if (!gate->handle) return;
        auto* held = new std::function<void()>(std::move(work));
        if (!PostMessageW(gate->handle, kWorkMessage, 0, reinterpret_cast<LPARAM>(held))) delete held;
    };
}

void SettingsWindow::Post(std::function<void()> work) {
    std::lock_guard<std::mutex> lock(postGate->mutex);
    if (!postGate->handle) return;
    auto* held = new std::function<void()>(std::move(work));
    if (!PostMessageW(postGate->handle, kWorkMessage, 0, reinterpret_cast<LPARAM>(held))) delete held;
}

void SettingsWindow::Hide() {
    Focus(nullptr);
    view.combo = nullptr;
    view.presses.clear();
    resizeEdge = 0;
    if (GetCapture() == surface.Handle()) ReleaseCapture();
    if (IsIconic(surface.Handle())) ShowWindow(surface.Handle(), SW_HIDE);
    surface.Hide();
    FrameClock::Instance().Stop(this);
    running = false;
    closing = -1;
    plateDirty = true;
    paintCache.Clear();
    if (visibilityChanged) visibilityChanged();
}

void SettingsWindow::Minimize() {
    if (!surface.Visible() || IsIconic(surface.Handle())) return;
    Focus(nullptr);
    view.combo = nullptr;
    resizeEdge = 0;
    if (GetCapture() == surface.Handle()) ReleaseCapture();
    ShowWindow(surface.Handle(), SW_MINIMIZE);
    if (visibilityChanged) visibilityChanged();
}

bool SettingsWindow::ProbePage(int index, float scroll) {
    if (index < 0 || index >= int(sections.size()) || !SectionShown(index)) return false;
    page = index;
    // The lower settings capture should exercise a real connected display's overrides.
    if (scroll > 0 && index == SectionIndex(L"모니터와 크기")) {
        for (const auto& block : sections[index].blocks) {
            if (block.kind == Kind::Expander) {
                view.expanded.insert(&block);
                break;
            }
        }
    }
    view.arrival = 2;
    opening = 1;
    closing = -1;
    RebuildSearchIndex();
    RefreshMatches();
    previous = -1;
    Render();
    float limit = std::max(0.f, pageExtent - (BodyBottom() - kBody));
    pageScroll.value = pageScroll.from = pageScroll.to = std::min(scroll, limit);
    Render();
    return true;
}

Json SettingsWindow::ProbeSearchSuggestions(auto& checks, auto& record) {
    Focus(&search);
    for (wchar_t character : std::wstring(L"미디어"))
        SendMessageW(surface.Handle(), WM_CHAR, character, 0);
    bool searchMatches = query == L"미디어" && !matching.empty() && matching.front() == SectionIndex(L"미디어와 전체화면");
    record(L"Search suggests the matching section without taking the user away", searchMatches &&
           page != SectionIndex(L"미디어와 전체화면"));
    Focus(nullptr);
    search.SetText(L"");
    Search();

    // The window, what it draws and where it takes the pointer must agree, at whatever scale it has.
    auto agrees = [&] {
        RECT window{}, region{};
        GetWindowRect(surface.Handle(), &window);
        int w = window.right - window.left, h = window.bottom - window.top;
        return std::abs(w - int(windowWidth * surface.Scale() + .5f)) <= 1 && std::abs(h - int(windowHeight * surface.Scale() + .5f)) <= 1 &&
               surface.PixelWidth() == w && surface.PixelHeight() == h && GetWindowRgnBox(surface.Handle(), &region) != ERROR &&
               region.right >= w && region.bottom >= h;
    };
    auto rescale = [&](UINT dpi) {
        RECT window{};
        GetWindowRect(surface.Handle(), &window);
        RECT suggested{window.left, window.top, window.left + LONG(windowWidth * dpi / 96), window.top + LONG(windowHeight * dpi / 96)};
        SendMessageW(surface.Handle(), WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&suggested));
    };
    float own = surface.Scale();
    UINT monitorDpi = GetDpiForWindow(surface.Handle()), other = monitorDpi == 96 ? 144 : 96;
    Hide();
    rescale(other);  // what a window that was hidden over a monitor change still believes
    Open();
    record(L"Opening after a monitor change takes the monitor's scale and fits", std::abs(surface.Scale() - own) < .001f && agrees());
    rescale(other);
    record(L"A scale change while open keeps size, drawing and pointer area together", std::abs(surface.Scale() - other / 96.f) < .001f && agrees());
    SendMessageW(surface.Handle(), WM_DISPLAYCHANGE, 32, 0);
    record(L"A display change sizes the open window for the monitor again", std::abs(surface.Scale() - own) < .001f && agrees());

    const float usualWidth = windowWidth, usualHeight = windowHeight;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromWindow(surface.Handle(), MONITOR_DEFAULTTONEAREST), &info);
    RECT filled{};
    ToggleMaximize();
    GetWindowRect(surface.Handle(), &filled);
    record(L"Maximizing fills the work area and draws to its edges", maximized && EqualRect(&filled, &info.rcWork) && agrees());
    ToggleMaximize();
    record(L"Restoring brings the earlier size back", !maximized && std::abs(windowWidth - usualWidth) < 1 && std::abs(windowHeight - usualHeight) < 1 && agrees());
    RECT smallest = filled;
    smallest.right = smallest.left + LONG(std::lround(kMinWidth * surface.Scale()));
    smallest.bottom = smallest.top + LONG(std::lround(kMinHeight * surface.Scale()));
    ApplyWindowBounds(smallest, false);
    SaveWindowSize();
    Hide();
    Open();
    record(L"A changed size is kept for the next opening", std::abs(windowWidth - kMinWidth) < 1 && std::abs(windowHeight - kMinHeight) < 1 && agrees());
    windowWidth = usualWidth;
    windowHeight = usualHeight;
    SaveWindowSize();
    Hide();
    Open();
    return checks;
}

void SettingsWindow::ProbeTouchSlider(auto& record, auto& savedOpacity, auto& slider) {
    auto contact = [&](UINT message, float x, float y, ULONGLONG time) {
        POINT at{int(x * surface.Scale()), int(y * surface.Scale())};
        ClientToScreen(surface.Handle(), &at);
        input::TouchInput::For(surface.Handle())->Feed({message, 1, POINTER_FLAG_PRIMARY | POINTER_FLAG_INCONTACT, at, time});
    };
    auto sliderSpot = std::find_if(spots.begin(), spots.end(), [&](const Spot& spot) { return spot.key == Key{slider, 0}; });
    bool touched = slider && sliderSpot != spots.end();
    if (touched) {
        D2D1_RECT_F box = sliderSpot->rect;
        float y = (box.top + box.bottom) / 2;
        contact(WM_POINTERDOWN, box.left + (box.right - box.left) * .2f, y, 100);
        contact(WM_POINTERUPDATE, box.left + (box.right - box.left) * .8f, y, 150);
        contact(WM_POINTERUP, box.left + (box.right - box.left) * .8f, y, 180);
    }
    int opacity = slider ? slider->get() : -1;
    record(L"Touch slider commits the selected display through the actual control", touched && opacity > 60 && opacity < 100 &&
           savedOpacity() == opacity && !dragging);

    bool scrolled = false;
    for (int section = 0; section < int(sections.size()); ++section) {
        if (!ProbePage(section, 0) || pageExtent - (BodyBottom() - kBody) < 24)
            continue;
        std::string before = Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize();
        // Use the pane gutter, not a switch or slider that claims the contact.
        const auto time = GetTickCount64() + ULONGLONG(section) * 300;
        contact(WM_POINTERDOWN, windowWidth - 20, kBody + 220, time);
        contact(WM_POINTERUPDATE, windowWidth - 20, kBody + 80, time + 50);
        contact(WM_POINTERUP, windowWidth - 20, kBody + 80, time + 80);
        scrolled = pageScroll.to > 0 && before == Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize();
        if (scrolled) break;
    }
    record(L"Touch scroll changes the viewport without activating a row", scrolled);
}

void SettingsWindow::ProbeVersionSwitch(auto& record, auto& click, auto& block) {
    int savedUi = prefs.Int("UIVersion", 85);
    ProbePage(SectionIndex(L"UI 버전"), 0);
    bool dropdown = click({&kVersionKey, 0}) && view.combo == &kVersionKey &&
                    view.comboOptions.size() == (update::FluidAvailable() ? 4u : 3u);
    record(L"Version dropdown opens with only available choices", dropdown);
    bool chosen = dropdown && click({&kDropKey, 10});
    record(L"Version dropdown selection is saved through pointer messages", chosen && prefs.Int("UIVersion", 85) == 85);
    prefs.Edit([savedUi](Json& data) { data.Set("UIVersion", Json::Of(double(savedUi))); });
    style::Reload();

    Block* position = block(Kind::Combo, L"CPU와 메모리", 0);
    const bool positionOpened = position && position->compact && click({position, 0}) &&
                                view.combo == position && view.comboOptions.size() == 3 &&
                                view.comboBox.left > (kPageLeft + windowWidth) / 2;
    record(L"Compact widget placement opens and selects a side",
           positionOpened && click({&kDropKey, 12}) && position->get() == 2);

    Block* animations = block(Kind::Toggle, L"부드러운 전환", 0);
    int before = animations && animations->get ? animations->get() : -1;
    bool toggled = animations && click({animations, 0});
    record(L"Toggle click changes the saved setting", toggled && animations->get() == 1 - before);
    if (animations)
        animations->set(before);
    Block* charge = block(Kind::Charge, L"충전 효과 미리 보기", 0);
    record(L"Charge preview starts from its actual button", charge && click({charge, 1}) && ChargePreviewRunning());
}

void SettingsWindow::ProbeTextInput(auto& record, auto& block) {
    Block* input = block(Kind::Input, L"적용", 0);
    auto field = view.fields.find(input);
    bool entered = input && !input->masked && field != view.fields.end() && field->second.box;
    const auto oldPlace = host.place;
    std::wstring supplied;
    host.place = [&supplied](const std::wstring& value, std::function<void(const std::wstring&)>) { supplied = value; };
    if (entered) {
        field->second.box->SetText(L"");
        Focus(field->second.box.get());
        for (wchar_t character : std::wstring(L"native-ui-fixture"))
            SendMessageW(Handle(), WM_CHAR, character, 0);
        SendMessageW(Handle(), WM_KEYDOWN, VK_RETURN, 0);
    }
    host.place = oldPlace;
    record(L"Forecast location is dispatched on Enter without account setup", entered && supplied == L"native-ui-fixture");
    search.SetText(L"");
}

bool SettingsWindow::MapControlBox(auto& key) {
    auto found = std::find_if(spots.begin(), spots.end(), [key](const Spot& spot) { return spot.key == key; });
    if (found == spots.end())
        return false;
    D2D1_RECT_F box = found->rect;
    LPARAM point = MAKELPARAM(int((box.left + box.right) * .5f * surface.Scale()), int((box.top + box.bottom) * .5f * surface.Scale()));
    SendMessageW(surface.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, point);
    SendMessageW(surface.Handle(), WM_LBUTTONUP, 0, point);
    Render();
    return true;
}

settings::Block* SettingsWindow::FindSectionBlock(auto& kind, const wchar_t*& title, float& scroll) {
    for (size_t section = 0; section < sections.size(); ++section) {
        for (auto& item : sections[section].blocks) {
            if (item.kind != kind || item.title != title) continue;
            if (!ProbePage(int(section), scroll)) return nullptr;
            return &item;
        }
    }
    return nullptr;
}

Json SettingsWindow::ProbeControls() {
    Json checks = Json::Array();
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return checks;
    auto record = [&](const wchar_t* name, bool passed) {
        Json check = Json::Object();
        check.Set("name", Json::Of(std::wstring(name)));
        check.Set("passed", Json::Of(passed));
        checks.Push(std::move(check));
    };
    auto click = [&](Key key) {
        return MapControlBox(key);
    };
    auto block = [&](Kind kind, const wchar_t* title, float scroll) -> Block* {
        return FindSectionBlock(kind, title, scroll);
    };
    ProbeVersionSwitch(record, click, block);

    const auto displays = ReadWidgetScreens();
    const std::wstring display = displays.empty() ? L"" : displays.front().id;
    prefs.Edit([display](Json& data) {
        data.Set("WidgetSettingsMonitor", Json::Of(display));
        widgets::SetDisplayStyle(data, display, "Glass", Json::Of(false));
    });
    auto savedOpacity = [display] {
        const Json disk = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
        return widgets::ReadDisplayStyle(disk, display).opacity;
    };
    Block* slider = block(Kind::Slider, L"위젯 불투명도", 100000);
    record(L"Slider release commits to the selected display", slider && click({slider, 0}) && slider->get() == 55 && savedOpacity() == 55);

    ProbeTouchSlider(record, savedOpacity, slider);

    ProbeTextInput(record, block);
    return ProbeSearchSuggestions(checks, record);
}

void SettingsWindow::LoadSavedSize() {
    const int savedW = prefs.Int("SettingsWindowWidth", 0);
    const int savedH = prefs.Int("SettingsWindowHeight", 0);
    windowWidth = savedW >= int(kMinWidth) ? float(savedW) : kWidth;
    windowHeight = savedH >= int(kMinHeight) ? float(savedH) : kHeight;
    restoreWidth = windowWidth;
    restoreHeight = windowHeight;
}

void SettingsWindow::SaveWindowSize() {
    if (maximized) return;
    const int saveW = std::max(int(kMinWidth), int(std::lround(windowWidth)));
    const int saveH = std::max(int(kMinHeight), int(std::lround(windowHeight)));
    if (prefs.Int("SettingsWindowWidth", 0) == saveW && prefs.Int("SettingsWindowHeight", 0) == saveH) return;
    prefs.Edit([saveW, saveH](Json& data) {
        data.Set("SettingsWindowWidth", Json::Of(double(saveW)));
        data.Set("SettingsWindowHeight", Json::Of(double(saveH)));
    });
}

void SettingsWindow::ApplyWindowBounds(const RECT& bounds, bool isMaximized) {
    const int pxW = std::max(1, int(bounds.right - bounds.left));
    const int pxH = std::max(1, int(bounds.bottom - bounds.top));
    const float scale = surface.Scale();
    const bool sizeChanged = pxW != surface.PixelWidth() || pxH != surface.PixelHeight() || maximized != isMaximized;
    maximized = isMaximized;
    windowWidth = std::max(1.f, pxW / scale);
    windowHeight = std::max(1.f, pxH / scale);
    surface.Place(bounds.left, bounds.top, pxW, pxH);
    SetWindowPos(surface.Handle(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    surface.SetInputArea(D2D1::RectF(0, 0, windowWidth, windowHeight));
    surface.SetGlassShape(D2D1::RectF(0, 0, windowWidth, windowHeight), CornerRadius());
    if (sizeChanged) {
        paintCache.Clear();
        plateDirty = true;
        const float pageLimit = std::max(0.f, pageExtent - (BodyBottom() - kBody));
        if (pageScroll.value > pageLimit || pageScroll.to > pageLimit) {
            pageScroll = Tween{};
            pageScroll.value = pageScroll.from = pageScroll.to = std::min(pageScroll.value, pageLimit);
        }
        const float listLimit = std::max(0.f, listExtent - (ListBottom() - kListTop));
        if (listScroll.value > listLimit || listScroll.to > listLimit) {
            listScroll = Tween{};
            listScroll.value = listScroll.from = listScroll.to = std::min(listScroll.value, listLimit);
        }
    }
    Render();
}

void SettingsWindow::ToggleMaximize() {
    HMONITOR monitor = MonitorFromWindow(surface.Handle(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return;
    view.combo = nullptr;
    if (!maximized) {
        GetWindowRect(surface.Handle(), &restoreRect);
        restoreWidth = windowWidth;
        restoreHeight = windowHeight;
        ApplyWindowBounds(info.rcWork, true);
        return;
    }
    const float scale = surface.Scale();
    const int workW = info.rcWork.right - info.rcWork.left, workH = info.rcWork.bottom - info.rcWork.top;
    const int w = std::clamp(int(std::lround(restoreWidth * scale)), std::min(workW, int(std::lround(kMinWidth * scale))), workW);
    const int h = std::clamp(int(std::lround(restoreHeight * scale)), std::min(workH, int(std::lround(kMinHeight * scale))), workH);
    int left = !IsRectEmpty(&restoreRect) ? restoreRect.left : info.rcWork.left + (workW - w) / 2;
    int top = !IsRectEmpty(&restoreRect) ? restoreRect.top : info.rcWork.top + (workH - h) / 2;
    left = std::clamp(left, int(info.rcWork.left), int(info.rcWork.right) - w);
    top = std::clamp(top, int(info.rcWork.top), int(info.rcWork.bottom) - h);
    ApplyWindowBounds(RECT{left, top, left + w, top + h}, false);
}

int SettingsWindow::ResizeEdgeAt(float x, float y) const {
    if (maximized || view.combo || closing >= 0) return 0;
    constexpr float kEdge = 8.f, kCorner = 16.f;
    bool left = x >= 0.f && x < kEdge;
    bool right = x >= windowWidth - kEdge && x <= windowWidth;
    bool top = y >= 0.f && y < kEdge;
    bool bottom = y >= windowHeight - kEdge && y <= windowHeight;
    if (!left && !right && !top && !bottom) return 0;
    if (left || right) {
        if (y < kCorner) top = true;
        else if (y >= windowHeight - kCorner) bottom = true;
    }
    if (top || bottom) {
        if (x < kCorner) left = true;
        else if (x >= windowWidth - kCorner) right = true;
    }
    return (left ? 1 : 0) | (right ? 2 : 0) | (top ? 4 : 0) | (bottom ? 8 : 0);
}

void SettingsWindow::UpdateResize() {
    POINT now{};
    GetCursorPos(&now);
    const int dx = now.x - resizeAnchor.x;
    const int dy = now.y - resizeAnchor.y;
    HMONITOR monitor = MonitorFromRect(&resizeStart, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    const float scale = surface.Scale();
    const int workW = std::max(1, int(info.rcWork.right - info.rcWork.left));
    const int workH = std::max(1, int(info.rcWork.bottom - info.rcWork.top));
    const int minW = std::min(workW, int(std::lround(kMinWidth * scale)));
    const int minH = std::min(workH, int(std::lround(kMinHeight * scale)));
    RECT next = resizeStart;
    if (resizeEdge & 1) {
        const int maxLeft = int(next.right) - minW;
        const int minLeft = std::max(int(info.rcWork.left), int(next.right) - workW);
        next.left = std::clamp(int(resizeStart.left) + dx, minLeft, maxLeft);
    } else if (resizeEdge & 2) {
        const int minRight = int(next.left) + minW;
        const int maxRight = std::min(int(info.rcWork.right), int(next.left) + workW);
        next.right = std::clamp(int(resizeStart.right) + dx, minRight, maxRight);
    }
    if (resizeEdge & 4) {
        const int maxTop = int(next.bottom) - minH;
        const int minTop = std::max(int(info.rcWork.top), int(next.bottom) - workH);
        next.top = std::clamp(int(resizeStart.top) + dy, minTop, maxTop);
    } else if (resizeEdge & 8) {
        const int minBottom = int(next.top) + minH;
        const int maxBottom = std::min(int(info.rcWork.bottom), int(next.top) + workH);
        next.bottom = std::clamp(int(resizeStart.bottom) + dy, minBottom, maxBottom);
    }
    ApplyWindowBounds(next, false);
}

void SettingsWindow::Place() {
    HMONITOR monitor = surface.Visible() ? MonitorFromWindow(surface.Handle(), MONITOR_DEFAULTTONEAREST)
                                         : PointerMonitor();
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    int workWidth = info.rcWork.right - info.rcWork.left, workHeight = info.rcWork.bottom - info.rcWork.top;
    // The monitor may have changed since the window last showed: its scale is read now. On a screen too small for the
    // window at that scale, everything is drawn smaller rather than cut off.
    surface.SetZoom(1);
    surface.UseMonitorDpi(monitor);
    if (maximized) {
        ApplyWindowBounds(info.rcWork, true);
        return;
    }
    const float baseScale = surface.Scale();
    const float maxLogicalW = workWidth / baseScale, maxLogicalH = workHeight / baseScale;
    if (windowWidth > maxLogicalW && maxLogicalW >= kMinWidth) windowWidth = maxLogicalW;
    if (windowHeight > maxLogicalH && maxLogicalH >= kMinHeight) windowHeight = maxLogicalH;
    float fit = std::min({1.f, workWidth / (windowWidth * baseScale), workHeight / (windowHeight * baseScale)});
    if (fit < .999f) {
        surface.SetZoom(fit);
        surface.UseMonitorDpi(monitor);
    }
    float s = surface.Scale();
    int w = std::min(int(windowWidth * s + .5f), workWidth), h = std::min(int(windowHeight * s + .5f), workHeight);
    surface.Place(info.rcWork.left + (workWidth - w) / 2, info.rcWork.top + (workHeight - h) / 2, w, h);
    // Surface places panels above everything; this one is an ordinary window.
    SetWindowPos(surface.Handle(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    surface.SetInputArea(D2D1::RectF(0, 0, windowWidth, windowHeight));
    surface.SetGlassShape(D2D1::RectF(0, 0, windowWidth, windowHeight), CornerRadius());
    paintCache.Clear();
    plateDirty = true;
}

bool SettingsWindow::SectionShown(int index) const {
    if (index < 0 || index >= int(sections.size()) || SectionEmpty(index)) return false;
    for (; index >= 0; index = sections[size_t(index)].parent) {
        const auto& section = sections[size_t(index)];
        if (section.visible && !section.visible()) return false;
    }
    return true;
}

// Nothing to set there now, neither on it nor below it.
bool SettingsWindow::SectionEmpty(int index) const {
    const auto& section = sections[size_t(index)];
    if (section.versionPicker) return false;
    for (const auto& block : section.blocks)
        if (block.kind != Kind::Heading && (!block.visible || block.visible())) return false;
    return std::all_of(section.destinations.begin(), section.destinations.end(), [this](int child) { return !SectionShown(child); });
}

int SettingsWindow::SectionIndex(const std::wstring& name) const {
    for (size_t i = 0; i < sections.size(); ++i) {
        if (sections[i].name == name) return int(i);
    }
    return -1;
}

int SettingsWindow::RootOf(int index) const {
    if (index < 0 || index >= int(sections.size())) return -1;
    while (sections[size_t(index)].parent >= 0) index = sections[size_t(index)].parent;
    return index;
}

std::wstring SettingsWindow::PathFor(int index, bool includeSelf) const {
    std::wstring path;
    if (index < 0 || index >= int(sections.size())) return path;
    if (!includeSelf) index = sections[size_t(index)].parent;
    for (; index >= 0; index = sections[size_t(index)].parent) {
        const auto title = loc::T(sections[size_t(index)].name);
        path = path.empty() ? title : title + L"  ›  " + path;
    }
    return path;
}

void SettingsWindow::FinishSearch() {
    if (query.empty()) return;
    search.SetText(L"");
    query.clear();
    listScroll = Tween{};
    RefreshMatches();
    if (focused == &search) Focus(nullptr);
}

void SettingsWindow::Navigate(int index) {
    FinishSearch();
    Choose(index);
}

void SettingsWindow::Back() {
    if (!SectionShown(page)) return;
    const int parent = sections[size_t(page)].parent;
    if (parent >= 0) Navigate(parent);
}

void SettingsWindow::Choose(int index) {
    if (!SectionShown(index))
        return;
    if (index == page) {
        Render();
        return;
    }
    if (focused && focused != &search) Focus(nullptr);
    sectionScroll[size_t(page)] = pageScroll.value;
    forward = sections[size_t(page)].parent != index && index >= page;
    view.flash = view.locate = nullptr;
    locating = false;
    previous = style::Animations() && !style::Fluid() ? page : -1;
    view.arrival = style::Fluid() && style::Animations() ? 0 : 2;
    previousScroll = pageScroll.value;
    turning = 0;
    page = index;
    status.clear();
    view.combo = nullptr;
    pageScroll.value = pageScroll.from = pageScroll.to = sectionScroll[size_t(index)];
    pageScroll.duration = pageScroll.elapsed = 0;
    Animate();
}

bool SettingsWindow::AnimatePageMotion(double& seconds, bool& moving) {
    for (auto& [key, press] : view.presses) {
        press.Step(seconds);
        moving = moving || press.Moving();
    }
    if (view.flash) {
        view.flashTime += seconds;
        if (view.flashTime >= ViewState::kFlashSeconds) view.flash = nullptr;
        else moving = true;
    }
    pageScroll.Step(seconds);
    listScroll.Step(seconds);
    moving = moving || pageScroll.Moving() || listScroll.Moving();
    if (previous >= 0) {
        turning += seconds;
        if (turning >= .26) previous = -1;
        else moving = true;
    }
    Render();
    if (locating && view.locatedTop >= 0) {
        // The shown setting is found once drawn: scroll it under the page title, with some room above.
        locating = false;
        float limit = std::max(0.f, pageExtent - (BodyBottom() - kBody));
        float target = std::clamp(view.locatedTop + pageScroll.value - kBody - 64, 0.f, limit);
        view.locate = nullptr;
        if (std::abs(target - pageScroll.to) > 1) pageScroll.Start(target, .42, .92);
        moving = true;
    } else if (locating) {
        // a hidden block is never drawn: stop looking after a while.
        locating = ++locateTries < 30;
        moving = true;
    }
    // Drawing may have started a switch moving.
    for (auto& [block, tween] : view.toggles) moving = moving || tween.Moving();
    moving = moving || ChargePreviewRunning();
    running = moving;
    return moving;
}

// Runs the frame clock while anything moves, drawing each frame.
void SettingsWindow::Animate() {
    if (!surface.Visible() || IsIconic(surface.Handle()))
        return;
    Render();
    if (running) return;
    running = true;
    FrameClock::Instance().Run(this, [this](double seconds) {
        bool moving = false;
        if (closing >= 0) {
            closing += seconds * style::Pace();
            if (closing >= .18 || !style::Animations()) {
                Hide();
                return false;
            }
            moving = true;
        }
        if (style::Animations()) {
            opening = std::min(1.0, opening + seconds * style::Pace());
            view.arrival = style::Fluid() ? std::min(2.0, view.arrival + seconds * style::Pace()) : 2;
            moving = moving || opening < .3 || view.arrival < 1.1;
        } else {
            opening = 1;
            view.arrival = 2;
        }
        for (auto& [block, tween] : view.toggles) {
            tween.Step(seconds);
            moving = moving || tween.Moving();
        }
        return AnimatePageMotion(seconds, moving);
    });
}

void SettingsWindow::DrawWindowChrome(ID2D1DeviceContext*& context) {
    PaintScope cached(paintCache, context, paintCacheEnabled);
    spots.clear();
    named = access::Asked();
    const float corner = CornerRadius();
    D2D1_RECT_F all = D2D1::RectF(0, 0, windowWidth, windowHeight);
    if (!style::Fluid()) {
        Fill(context, all, corner, palette.surface);
        Stroke(context, all, corner, palette.stroke, 1);
    }
    draw::Label(context, loc::T(L"설정"), 34, DWRITE_FONT_WEIGHT_BOLD, Align::Leading,
                D2D1::RectF(35, 36, 300, 82), palette.text, false);

    BlockPainter painter(context, palette, view, spots, all);
    D2D1_RECT_F minBox = MinimizeRect();
    Key minKey{&kMinimizeKey, 1};
    painter.Button(minBox, minKey, [&] {
        if (hover == minKey) Fill(context, minBox, kChromeSize / 2, palette.accentLight);
        const float cx = (minBox.left + minBox.right) * .5f, cy = (minBox.top + minBox.bottom) * .5f;
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(palette.text, brush.Put());
        if (brush) context->DrawLine(D2D1::Point2F(cx - 5.5f, cy), D2D1::Point2F(cx + 5.5f, cy), brush.Get(), 1.5f);
    }, [this] { Minimize(); });
    if (!spots.empty() && spots.back().key == minKey) spots.back().name = loc::T(L"최소화");
    D2D1_RECT_F maxBox = MaximizeRect();
    Key maxKey{&kMaximizeKey, 1};
    painter.Button(maxBox, maxKey, [&] {
        if (hover == maxKey) Fill(context, maxBox, kChromeSize / 2, palette.accentLight);
        const float cx = (maxBox.left + maxBox.right) * .5f, cy = (maxBox.top + maxBox.bottom) * .5f;
        if (!maximized) {
            Stroke(context, D2D1::RectF(cx - 5.5f, cy - 5.5f, cx + 5.5f, cy + 5.5f), 2.5f, palette.text, 1.5f);
        } else {
            Stroke(context, D2D1::RectF(cx - 5.5f, cy - 3.5f, cx + 3.5f, cy + 5.5f), 2.f, palette.text, 1.5f);
            Com<ID2D1SolidColorBrush> brush;
            context->CreateSolidColorBrush(palette.text, brush.Put());
            if (brush) {
                context->DrawLine(D2D1::Point2F(cx - 2.5f, cy - 5.5f), D2D1::Point2F(cx + 5.5f, cy - 5.5f), brush.Get(), 1.5f);
                context->DrawLine(D2D1::Point2F(cx + 5.5f, cy - 5.5f), D2D1::Point2F(cx + 5.5f, cy + 2.5f), brush.Get(), 1.5f);
            }
        }
    }, [this] { ToggleMaximize(); });
    if (!spots.empty() && spots.back().key == maxKey) spots.back().name = loc::T(maximized ? L"이전 크기로 복원" : L"최대화");
    D2D1_RECT_F close = CloseRect();
    Key closeKey{&kCloseKey, 1};
    painter.Button(close, closeKey, [&] {
        if (hover == closeKey) Fill(context, close, kChromeSize / 2, palette.accentLight);
        glyphs::Draw(context, "close", palette.text, D2D1::Point2F((close.left + close.right) * .5f, (close.top + close.bottom) * .5f), 19);
    }, [this] { Dismiss(); });
    if (!sections.empty() && sections[size_t(page)].parent >= 0) {
        const auto back = D2D1::RectF(kPageLeft, 40, kPageLeft + 38, 78);
        const Key backKey{&kBackKey, 1};
        painter.Button(back, backKey, [&] {
            if (hover == backKey) Fill(context, back, 18, palette.accentLight);
            glyphs::Draw(context, "back", palette.text, D2D1::Point2F(back.left + 19, back.top + 19), 19);
        }, [this] { Back(); });
        Words(context, PathFor(page, false), 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
              D2D1::RectF(back.right + 10, 42, minBox.left - 14, 77), palette.muted);
    }
    if (!status.empty())
        Words(context, status, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(kContentRight, 82, windowWidth - kContentRight, 101), palette.muted);

    Left(context);
    Right(context);
    DropDown(context);
    DrawKeyed(context);
}

void SettingsWindow::Render() {
    if (!surface.Visible() && !preparing)
        return;
    PreparePlate();
    ShowMotion();
    // The page the version change took away (the Fluid one).
    if (!sections.empty() && !SectionShown(page)) page = 0;
    surface.Draw([this](ID2D1DeviceContext* context) {
        DrawWindowChrome(context);
    });
}

static std::wstring SummaryText(const Section& section) {
    std::wstring summary = loc::T(section.summary);
    if (!summary.empty()) return summary;
    for (const auto& part : section.summaryParts) {
        if (!summary.empty()) summary += L" · ";
        summary += loc::T(part);
    }
    return summary;
}

float SettingsWindow::Page(ID2D1DeviceContext* context, int index, float scroll, std::vector<Spot>& into) {
    const Section& section = sections[size_t(index)];
    const float bodyBottom = BodyBottom();
    D2D1_RECT_F area = D2D1::RectF(kPageLeft, kBody, windowWidth - kRight, bodyBottom);
    float right = ContentRight(pageExtent > bodyBottom - kBody);
    float y = kBody - scroll;
    // The page's mark, its name and what is on it.
    const float words = kPageLeft + 64;
    const std::wstring summary = SummaryText(section);
    const float text = summary.empty() ? 0.f : Paragraph(nullptr, summary, 14, words, 0, right - words - 12, palette.muted);
    const float tall = std::max(48.f, 38 + text);
    const auto header = D2D1::RectF(kPageLeft + 4, y, right, y + tall);
    auto heading = [&] {
        DrawColorBadge(context, section.icon, D2D1::Point2F(kPageLeft + 30, y + tall / 2), 46);
        Words(context, section.name, 28, DWRITE_FONT_WEIGHT_BOLD, Align::Leading,
              text > 0 ? D2D1::RectF(words, y, right, y + 36) : D2D1::RectF(words, y, right, y + tall), palette.text);
        if (text > 0) Paragraph(context, summary, 14, words, y + 38, right - words - 12, palette.muted);
    };
    if (style::Fluid() && view.arrival < .35)
        fluid_look::Reveal(context, header, float(view.arrival / .35), heading);
    else
        heading();
    const float top = header.bottom + 18;
    BlockPainter painter(context, palette, view, into, area);
    // General shows its common switches first. Elsewhere, shortcut rows are placed
    // before the controls to give the user a clear way to enter a subpage.
    float bottom = top;
    if (index == 0) bottom = painter.Cards(section.blocks, kPageLeft, right, bottom);
    bottom = Destinations(context, section, bottom, right, into);
    if (index != 0) bottom = painter.Cards(section.blocks, kPageLeft, right, bottom);
    if (section.versionPicker) {
        const size_t before = into.size();
        bottom = VersionPicker(context, bottom, right, into);
        if (style::Fluid() && style::Animations() && view.arrival < fluid_look::kArriveSeconds)
            into.resize(before);
    }
    return bottom + scroll - kBody - 16;
}

void SettingsWindow::Right(ID2D1DeviceContext* context) {
    if (sections.empty()) return;
    const float bodyBottom = BodyBottom();
    D2D1_RECT_F area = D2D1::RectF(kPageLeft - 2, kBody, windowWidth - kRight + 2, bodyBottom);
    context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    if (previous >= 0) {
        // SettingsPageMotion: the new page slides in 48 from the side it comes from while the old one leaves by 24.
        float move = float(SpringPosition(std::min(1.0, turning / .26), 1)), fade = float(SpringPosition(std::min(1.0, turning / .18), 1));
        float side = forward ? 1.f : -1.f;
        std::vector<Spot> unused;
        context->SetTransform(D2D1::Matrix3x2F::Translation(-24 * side * move, 0) * before);
        PushOpacity(context, 1 - fade);
        Page(context, previous, previousScroll, unused);
        context->PopLayer();
        context->SetTransform(D2D1::Matrix3x2F::Translation(48 * side * (1 - move), 0) * before);
        PushOpacity(context, fade);
        // The text fields retain their drawn coordinates. Accept input when the moving page has settled.
        pageExtent = Page(context, page, pageScroll.value, unused);
        context->PopLayer();
        context->SetTransform(before);
    } else {
        pageExtent = Page(context, page, pageScroll.value, spots);
    }
    context->PopAxisAlignedClip();
    Edges(context, D2D1::RectF(kPageLeft, kBody, ContentRight(pageExtent > bodyBottom - kBody), bodyBottom), pageScroll.value, pageExtent);
}

// ScrollEdges: an 18 DIP fade at an edge with more beyond it, and the 4 DIP scroll bar.
void SettingsWindow::Edges(ID2D1DeviceContext* context, const D2D1_RECT_F& at, float offset, float extent) {
    float view_ = at.bottom - at.top, limit = extent - view_;
    if (limit <= .5f) return;
    D2D1_COLOR_F clear = palette.surface;
    clear.a = 0;
    if (!style::Fluid() && offset > .5f)
        Gradient(context, D2D1::RectF(at.left, at.top, at.right, at.top + 18), 0, D2D1::Point2F(at.left, at.top), D2D1::Point2F(at.left, at.top + 18),
                 palette.surface, clear);
    if (!style::Fluid() && offset < limit - .5f)
        Gradient(context, D2D1::RectF(at.left, at.bottom - 18, at.right, at.bottom), 0, D2D1::Point2F(at.left, at.bottom - 18),
                 D2D1::Point2F(at.left, at.bottom), clear, palette.surface);
    float thumb = std::max(40.f, view_ * view_ / extent), top = at.top + (view_ - thumb) * std::clamp(offset / limit, 0.f, 1.f);
    Fill(context, D2D1::RectF(at.right + 4, top, at.right + 8, top + thumb), 2, palette.accentLight);
}

void SettingsWindow::DropDown(ID2D1DeviceContext* context) {
    if (!view.combo) return;
    D2D1_RECT_F all = D2D1::RectF(0, 0, windowWidth, windowHeight);
    BlockPainter painter(context, palette, view, spots, all);
    // A press anywhere else only closes it.
    painter.AddSpot({all, {&kDropKey, 0}, [this] {
                         view.combo = nullptr;
                         Render();
                     }});
    int count = int(view.comboOptions.size());
    float content = float(count) * 42, tall = std::min(320.f, content) + 10;
    float top = view.comboBox.bottom + 5;
    if (top + tall > windowHeight - 8) top = std::max(8.f, view.comboBox.top - 5 - tall);
    D2D1_RECT_F card = D2D1::RectF(view.comboBox.left, top, view.comboBox.right, top + tall);
    Fill(context, card, 14, style::Fluid() ? fluid_look::Pill() : palette.card);
    Stroke(context, card, 14, palette.stroke, 1);
    painter.AddSpot({card, {&kDropKey, 1}, nullptr});
    view.comboScroll = std::clamp(view.comboScroll, 0.f, std::max(0.f, content - (tall - 10)));
    D2D1_RECT_F inside = D2D1::RectF(card.left, card.top + 5, card.right, card.bottom - 5);
    context->PushAxisAlignedClip(inside, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    BlockPainter rows(context, palette, view, spots, inside);
    for (int i = 0; i < count; ++i) {
        float y = inside.top + float(i) * 42 - view.comboScroll;
        if (y + 42 < inside.top || y > inside.bottom) continue;
        D2D1_RECT_F item = D2D1::RectF(card.left + 6, y + 2, card.right - 6, y + 40);
        Key key{&kDropKey, i + 10};
        bool selected = i == view.comboSelected;
        if (selected) Fill(context, item, 10, palette.accent);
        else if (hover == key) Fill(context, item, 10, palette.accentLight);
        Words(context, view.comboOptions[size_t(i)], 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(item.left + 12, item.top, item.right - 12, item.bottom), selected ? palette.white : palette.text);
        Spot line{item, key, [this, i] {
                          auto pick = view.comboPick;
                          view.combo = nullptr;
                          if (pick) pick(i);
                          Animate();
                      }};
        line.name = loc::T(view.comboOptions[size_t(i)]);
        line.on = selected;
        rows.AddSpot(std::move(line));
    }
    context->PopAxisAlignedClip();
}

bool SettingsWindow::IsDropLine(const Key& key) { return key.first == &kDropKey && key.second >= 10; }

const Spot* SettingsWindow::HitTest(float x, float y) const {
    if (closing >= 0 || (style::Fluid() && opening < .12))
        return nullptr;
    for (auto spot = spots.rbegin(); spot != spots.rend(); ++spot)
        if (x >= spot->rect.left && x < spot->rect.right && y >= spot->rect.top && y < spot->rect.bottom) return &*spot;
    return nullptr;
}

void SettingsWindow::Hover(const Spot* spot) {
    Key next = spot ? spot->key : Key{nullptr, 0};
    if (next == hover) return;
    auto old = view.presses.find(hover);
    if (old != view.presses.end()) old->second.Leave();
    hover = next;
    if (spot && spot->button) view.presses[next].Enter();
    Animate();
}

// Focus moves to `field`; a box that applies on leaving does so now.
void SettingsWindow::Focus(TextField* field) {
    if (field == focused) return;
    TextField* old = focused;
    focused = field;
    if (old) {
        old->Focus(surface.Handle(), false);
        for (auto& [owner, entry] : view.fields)
            if (entry.box.get() == old && entry.commitOnLeave && entry.commit) {
                auto commit = entry.commit;
                commit(old->Committed());
            }
    }
    if (field) {
        field->redraw = [this] { Render(); };
        field->Focus(surface.Handle(), true);
        SetTimer(surface.Handle(), kBlink, TextField::BlinkMilliseconds(), nullptr);
    } else {
        KillTimer(surface.Handle(), kBlink);
    }
    Render();
}

bool SettingsWindow::FieldMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (!focused) return false;
    if (message == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE || w == VK_TAB) && !focused->Composing()) {
        if (focused == &search) {
            if (w == VK_RETURN) {
                if (query.empty()) return true;
                const auto needle = searchtext::Fold(query);
                const auto& matches = Matches();
                const bool exactPage = !matches.empty() &&
                    (searchIndex[size_t(matches.front())].title == needle || searchIndex[size_t(matches.front())].canonicalTitle == needle);
                if (!settingMatches.empty() && (!exactPage || settingIndex[size_t(settingMatches.front())].folded == needle))
                    Jump(settingIndex[size_t(settingMatches.front())]);
                else if (!matches.empty())
                    Navigate(matches.front());
            } else if (w == VK_ESCAPE) {
                if (search.Committed().empty()) {
                    Focus(nullptr);
                } else {
                    search.SetText(L"");
                    Search();
                }
            }
        } else {
            if (w == VK_RETURN) {
                for (auto& [owner, entry] : view.fields)
                    if (entry.box.get() == focused && entry.commit) {
                        auto commit = entry.commit;
                        commit(focused->Committed());
                        break;
                    }
            }
            Focus(nullptr);
        }
        return true;
    }
    return focused->Message(surface.Handle(), message, w, l, result);
}

void SettingsWindow::HandleComboView() {
    if (view.combo) {
        view.combo = nullptr;
        Render();
    } else if (!query.empty()) {
        FinishSearch();
        Render();
    } else if (SectionShown(page) && sections[size_t(page)].parent >= 0) {
        Back();
    } else {
        Dismiss();
    }
}

bool SettingsWindow::ActivateSettingsSpot(float& x, float& y) {
    if (resizeEdge) {
        resizeEdge = 0;
        ReleaseCapture();
        SaveWindowSize();
        return true;
    }
    Key was = down;
    down = Key{nullptr, 0};
    ReleaseCapture();
    if (dragging) {
        auto release = dragging;
        dragging = nullptr;
        release(x, true);
        Animate();
        return true;
    }
    const Spot* spot = HitTest(x, y);
    auto press = view.presses.find(was);
    if (press != view.presses.end()) press->second.Up(spot && spot->key == was);
    if (spot && spot->key == was && spot->click) {
        auto click = spot->click;  // the click redraws, which rebuilds the spots
        click();
    }
    if (surface.Visible() && !IsIconic(surface.Handle())) Animate();
    return true;
}

bool SettingsWindow::ApplyScrollStep(WPARAM& wParam, LPARAM& lParam, float& scale) {
    POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ScreenToClient(surface.Handle(), &at);
    float px = at.x / scale, step = -GET_WHEEL_DELTA_WPARAM(wParam) / float(WHEEL_DELTA) * 48;
    if (view.combo) {
        view.comboScroll += step;
        Render();
        return true;
    }
    bool list = px < kPageLeft - 10;
    Tween& scroll = list ? listScroll : pageScroll;
    float limit = std::max(0.f, (list ? listExtent - (ListBottom() - kListTop) : pageExtent - (BodyBottom() - kBody)));
    float next = std::clamp(scroll.to + step, 0.f, limit);
    if (next != scroll.to) {
        scroll.Start(next, .135, 1);
        Animate();
    }
    return true;
}

bool SettingsWindow::FocusSettingsField(float& x, float& y) {
    if (const int edge = ResizeEdgeAt(x, y)) {
        ForgetKeyed();
        SetFocus(surface.Handle());
        resizeEdge = edge;
        GetCursorPos(&resizeAnchor);
        GetWindowRect(surface.Handle(), &resizeStart);
        SetCapture(surface.Handle());
        return true;
    }
    ForgetKeyed();
    SetFocus(surface.Handle());
    const Spot* spot = HitTest(x, y);
    TextField* field = spot ? spot->field : nullptr;
    down = spot ? spot->key : Key{nullptr, 0};
    if (spot && spot->drag) dragging = spot->drag;
    bool button = spot && spot->button;
    Key key = down;
    // Moving the focus redraws, which rebuilds the spots: nothing of `spot` is used after this.
    Focus(field);
    SetCapture(surface.Handle());
    if (button) view.presses[key].Down();
    if (dragging) dragging(x, false);
    Animate();
    return true;
}

bool SettingsWindow::TrackSettingsPointer(float& x, float& y) {
    if (!tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
        TrackMouseEvent(&track);
        tracking = true;
    }
    if (resizeEdge) {
        UpdateResize();
        return true;
    }
    if (dragging) {
        dragging(x, false);
        Render();
        return true;
    }
    Hover(HitTest(x, y));
    return true;
}

bool SettingsWindow::HandleHeaderPress(LPARAM& lParam, LRESULT& result, float& scale) {
    // The header drags the window (DragSettingsHeader); outer margins handle resize via HTCLIENT.
    POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ScreenToClient(surface.Handle(), &at);
    float px = at.x / scale, py = at.y / scale;
    if (ResizeEdgeAt(px, py) != 0) {
        result = HTCLIENT;
        return true;
    }
    result = !maximized && py <= kDragStrip && !view.combo && !HitTest(px, py) ? HTCAPTION : HTCLIENT;
    return true;
}

bool SettingsWindow::RouteControlInput(LPARAM& lParam, LRESULT& result, float& scale) {
    if (LOWORD(lParam) != HTCLIENT) return false;
    POINT at;
    GetCursorPos(&at);
    ScreenToClient(surface.Handle(), &at);
    const int edge = resizeEdge ? resizeEdge : ResizeEdgeAt(at.x / scale, at.y / scale);
    if (edge) {
        const wchar_t* cursor = IDC_ARROW;
        if (edge == (1 | 4) || edge == (2 | 8)) cursor = IDC_SIZENWSE;
        else if (edge == (2 | 4) || edge == (1 | 8)) cursor = IDC_SIZENESW;
        else if (edge == 1 || edge == 2) cursor = IDC_SIZEWE;
        else if (edge == 4 || edge == 8) cursor = IDC_SIZENS;
        SetCursor(LoadCursorW(nullptr, cursor));
        result = TRUE;
        return true;
    }
    const Spot* spot = HitTest(at.x / scale, at.y / scale);
    SetCursor(LoadCursorW(nullptr, spot && spot->field ? IDC_IBEAM : IDC_ARROW));
    result = TRUE;
    return true;
}

std::optional<bool> SettingsWindow::HandleWindowPointer(UINT& message, LPARAM& lParam, LRESULT& result, float& scale, float& x,
    float& y) {
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_ACTIVATE;
        return true;
    case WM_NCHITTEST: {
        return HandleHeaderPress(lParam, result, scale);
    }
    case WM_SETCURSOR: {
        return RouteControlInput(lParam, result, scale);
    }
    case WM_MOUSEMOVE: {
        return TrackSettingsPointer(x, y);
    }
    case WM_MOUSELEAVE:
        tracking = false;
        Hover(nullptr);
        return true;
    case WM_CANCELMODE:
        resizeEdge = 0;
        dragging = nullptr;
        if (auto press = view.presses.find(down); press != view.presses.end())
            press->second.Up(false);
        down = Key{nullptr, 0};
        if (GetCapture() == surface.Handle())
            ReleaseCapture();
        Animate();
        return true;
    case WM_NCLBUTTONDBLCLK:
        if (!view.combo) {
            ToggleMaximize();
            return true;
        }
        return false;
    case WM_LBUTTONDBLCLK:
        if (maximized && y <= kDragStrip && !view.combo && !HitTest(x, y)) {
            ToggleMaximize();
            return true;
        }
        return FocusSettingsField(x, y);
    case WM_LBUTTONDOWN: {
        return FocusSettingsField(x, y);
    }
    }
    return std::nullopt;
}

std::optional<bool> SettingsWindow::HandleWindowActions(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result, float& scale,
    float& x, float& y) {
    switch (message) {
    case WM_LBUTTONUP: {
        return ActivateSettingsSpot(x, y);
    }
    case WM_MOUSEWHEEL: {
        return ApplyScrollStep(wParam, lParam, scale);
    }
    case WM_TIMER:
        if (wParam == kBlink) {
            Render();
            return true;
        }
        return false;
    case WM_SYSKEYDOWN:
        if (wParam == VK_LEFT && (lParam & (1L << 29)) && !view.combo) {
            Back();
            return true;
        }
        return false;
    case WM_KEYDOWN:
        if (wParam == VK_F3 || (wParam == 'F' && (GetKeyState(VK_CONTROL) & 0x8000))) {
            Focus(&search);
            return true;
        }
        if (KeyedMessage(wParam)) return true;
        if (FieldMessage(message, wParam, lParam, result)) return true;
        if (wParam == VK_ESCAPE) {
            HandleComboView();
        }
        return true;
    }
    return std::nullopt;
}

std::optional<bool> SettingsWindow::HandleTextAndDisplay(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result) {
    switch (message) {
    case WM_CHAR:
    case WM_IME_STARTCOMPOSITION:
    case WM_IME_COMPOSITION:
    case WM_IME_ENDCOMPOSITION:
    case WM_IME_CHAR:
        return FieldMessage(message, wParam, lParam, result);
    case WM_DISPLAYCHANGE:
        // Another monitor or resolution: sized and centred again.
        if (surface.Visible()) {
            Place();
            Render();
        }
        return false;
    case WM_DPICHANGED:
        // Surface has taken the new scale and size; what is cut in pixels is made again.
        SetWindowPos(surface.Handle(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        surface.SetInputArea(D2D1::RectF(0, 0, windowWidth, windowHeight));
        surface.SetGlassShape(D2D1::RectF(0, 0, windowWidth, windowHeight), CornerRadius());
        paintCache.Clear();
        plateDirty = true;
        Render();
        return false;
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            FrameClock::Instance().Stop(this);
            running = false;
            KillTimer(surface.Handle(), kBlink);
            if (visibilityChanged) visibilityChanged();
            return true;
        }
        if ((wParam == SIZE_RESTORED || wParam == SIZE_MAXIMIZED) && surface.Visible()) {
            plateDirty = true;
            Render();
            if (visibilityChanged) visibilityChanged();
            return true;
        }
        return false;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_CLOSE) {
            Dismiss();
            return true;
        }
        if ((wParam & 0xFFF0) == SC_MAXIMIZE) {
            ToggleMaximize();
            return true;
        }
        return false;
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE:
        style::Reload();
        RefreshAppearance();
        Animate();
        return false;
    }
    return std::nullopt;
}

bool SettingsWindow::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale();
    float x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    result = 0;
    if (auto handled = HandleWindowPointer(message, l, result, scale, x, y)) return *handled;
    if (auto handled = HandleWindowActions(message, w, l, result, scale, x, y)) return *handled;
    if (auto handled = HandleTextAndDisplay(message, w, l, result)) return *handled;
    switch (message) {
    case kWorkMessage: {
        std::unique_ptr<std::function<void()>> work(reinterpret_cast<std::function<void()>*>(l));
        if (*work) (*work)();
        return true;
    }
    case kProbeMessage:
        // --panel-probe and tools: show page w scrolled by l.
        ProbePage(int(w), float(l));
        return true;
    case WM_CLOSE:
        Dismiss();
        return true;
    default:
        return false;
    }
}

}  // namespace otb
