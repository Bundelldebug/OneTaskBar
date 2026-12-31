#include "launcher/Switcher.h"
#include "gfx/Colours.h"

#include "PanelProbe.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "search/SearchText.h"
#include "shell/AdminSupport.h"
#include "settings/PrefSpecs.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "shell/WindowActivation.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Readability.h"
#include "ui/Style.h"
#include "gfx/FrameClock.h"

namespace otb {

namespace {

constexpr UINT_PTR kPulse = 1;
constexpr float kRadius = 28, kCardRadius = 21;
// The search line above the cards.
constexpr float kHeader = 38;
WindowSwitcher* hooked = nullptr;

int Wrap(int index, int count) { return count <= 0 ? 0 : (index % count + count) % count; }

HMONITOR WindowMonitor(HWND window) {
    if (IsIconic(window)) {
        WINDOWPLACEMENT placement{sizeof(placement)};
        if (GetWindowPlacement(window, &placement))
            return MonitorFromRect(&placement.rcNormalPosition, MONITOR_DEFAULTTONEAREST);
    }
    return MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
}

}  // namespace

WindowSwitcher::WindowSwitcher() : surface(L"One TaskBar · 창 전환", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
}

WindowSwitcher::~WindowSwitcher() {
    prepare = nullptr;
    ended = nullptr;
    Finish(false);
    RetireStrip();
}

void WindowSwitcher::Cycle(bool reverse, bool allMonitors) {
    int step = reverse ? -1 : 1;
    if (!Active()) {
        Open(step, GetForegroundWindow(), allMonitors);
        return;
    }
    if (items.empty()) return;
    Choose(Wrap(selected + step, int(items.size())));
}

bool WindowSwitcher::Fits(const AppWindow& window) const {
    if (query.empty()) return true;
    std::wstring file = window.executable;
    size_t slash = file.find_last_of(L"\\/");
    if (slash != std::wstring::npos) file = file.substr(slash + 1);
    std::wstring name = NameOf(window);
    return searchtext::Matches(name + L" " + window.title + L" " + file + L" " + searchtext::Aliases(name, window.appId), query);
}

// The cards that match what was typed, in the same order (most recently used first), those whose app name begins with
// it ahead of the rest; the first is chosen, so letting go of Alt brings it forward.
void WindowSwitcher::Filter() {
    HWND keep = selected >= 0 && selected < int(items.size()) ? items[size_t(selected)].handle : nullptr;
    items.clear();
    for (const auto& window : all)
        if (Fits(window)) items.push_back(window);
    if (!query.empty()) {
        std::wstring folded = searchtext::Fold(query);
        std::stable_partition(items.begin(), items.end(), [&](const AppWindow& window) {
            std::wstring name = searchtext::Fold(NameOf(window));
            return name.compare(0, folded.size(), folded) == 0;
        });
        selected = 0;
    } else {
        selected = 0;
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].handle == keep) selected = int(i);
    }
    Release();
    first = -1;
    Arrange();
}

void WindowSwitcher::Type(wchar_t character) {
    if (!Active() || query.size() >= 40) return;
    if (character == L' ' && (query.empty() || query.back() == L' ')) return;
    query += character;
    Filter();
}

void WindowSwitcher::Erase() {
    if (!Active() || query.empty()) return;
    query.pop_back();
    Filter();
}

void WindowSwitcher::Navigate(int key) {
    if (!Active()) return;
    int count = int(items.size());
    if (key == VK_DELETE) CloseWindowAt(selected);
    else if (key == VK_HOME) Choose(0);
    else if (key == VK_END) Choose(count - 1);
    else Choose(Wrap(selected + (key == VK_LEFT || key == VK_UP ? -1 : 1), count));
}

void WindowSwitcher::CloseWindowAt(int index) {
    if (index < 0 || index >= int(items.size())) return;
    HWND window = items[size_t(index)].handle;
    // A held key, or a window that asks before it closes.
    if (!IsWindow(window) || std::find(closing.begin(), closing.end(), window) != closing.end()) return;
    closing.push_back(window);
    admin::Close(window);
}

D2D1_RECT_F WindowSwitcher::CloseKey(const Tile& tile) {
    return D2D1::RectF(tile.card.right - 32, tile.card.top + 8, tile.card.right - 8, tile.card.top + 32);
}

int WindowSwitcher::HitClose(float x, float y) const {
    for (const auto& tile : tiles) {
        const auto box = CloseKey(tile);
        if (tile.index == selected && x - Shift() >= box.left && x - Shift() < box.right && y >= box.top && y < box.bottom) return tile.index;
    }
    return -1;
}

void WindowSwitcher::ProbeShow() {
    probing = true;
    Open(1, GetForegroundWindow());
}

void WindowSwitcher::Open(int step, HWND foreground, bool allMonitors) {
    if (exitElapsed >= 0) RetireStrip();
    query.clear();
    closing.clear();
    overClose = false;
    GetCursorPos(&pointer);
    Json settings;
    data::Load(L"settings.json", settings);
    const int monitorMode = prefs::kSwitcherMonitor.Read(settings);
    const bool perMonitor = !allMonitors && !probing && prefs::kSwitcherPerMonitor.Read(settings);
    HMONITOR cursorMonitor = MonitorFromPoint(pointer, MONITOR_DEFAULTTOPRIMARY);
    targetMonitor = monitorMode == 1 ? MonitorFromWindow(foreground, MONITOR_DEFAULTTOPRIMARY)
                  : monitorMode == 2 ? MonitorFromWindow(nullptr, MONITOR_DEFAULTTOPRIMARY)
                                     : cursorMonitor;
    all = ListAppWindows();
    if (all.size() > 256) all.resize(256);
    if (perMonitor) {
        std::vector<AppWindow> local;
        for (const auto& window : all)
            if (WindowMonitor(window.handle) == targetMonitor) local.push_back(window);
        if (!local.empty()) all = std::move(local);
    }
    items = all;
    if (items.empty()) {
        if (ended) ended();
        return;
    }
    origin = foreground;
    // SwitchSession: the next window after the one in front, or the first when the front window is not in the list.
    HWND root = foreground ? GetAncestor(foreground, GA_ROOT) : nullptr;
    int current = -1;
    for (size_t i = 0; i < items.size() && current < 0; ++i)
        if (items[i].handle == foreground || items[i].handle == root) current = int(i);
    selected = Wrap(current < 0 ? (step > 0 ? step - 1 : step) : current + step, int(items.size()));
    catalog = LoadCatalog();
    if (prepare) prepare();
    Arrange();
    hooked = this;
    if (!probing) {
        if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &WindowSwitcher::OutsideHook, GetModuleHandleW(nullptr), 0);
        SetTimer(surface.Handle(), kPulse, 120, nullptr);
    }
}

void WindowSwitcher::ShapeSwitcher(float& scale, int& y) {
    const int left = int(workLeft - std::lround(drawnWidth * scale / 2));
    const int w = int(std::lround(drawnWidth * scale)), h = int(std::lround(height * scale));
    if (!surface.Visible()) legibility = readability::For(RECT{left, y, left + w, y + h}, scale);
    D2D1_RECT_F shape = D2D1::RectF(0, 0, drawnWidth, height);
    surface.Place(left, y, w, h);
    surface.SetInputArea(shape);
    if (!surface.Visible()) {
        arrival.Begin([this, shape] {
            arrival.Glass(surface, shape, kRadius, legibility);
            // The thumbnails are DWM's, so they are faded in with the rest.
            DWM_THUMBNAIL_PROPERTIES properties{};
            properties.dwFlags = DWM_TNP_OPACITY;
            properties.opacity = BYTE(255 * (arrival.Running() ? arrival.Head() : 1.f));
            for (auto& tile : tiles)
                if (tile.thumbnail) DwmUpdateThumbnailProperties(tile.thumbnail, &properties);
            Render();
        });
    }
    arrival.Glass(surface, shape, kRadius, legibility);
    surface.SetPlateOpacity(1);
    surface.SetBackdropOpacity(1);
    surface.SetContentMotion(1, 1, .5f, 0, 0);
    if (!surface.Visible()) surface.Show();
    first = -1;
    Page();
    Render();
}

// SwitchLayout.Fit: the strip's size and place on the chosen monitor (cursor monitor by default).
void WindowSwitcher::Arrange() {
    HMONITOR monitor = targetMonitor ? targetMonitor : MonitorFromWindow(origin, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    surface.UseMonitorDpi(monitor);
    float scale = surface.Scale();
    float room = std::max(1.f, (info.rcWork.right - info.rcWork.left) / scale), tall = std::max(1.f, (info.rcWork.bottom - info.rcWork.top) / scale);
    float edge = std::min(16.f, room / 8), top = std::min(28.f, tall / 12), span = std::max(1.f, room - edge * 2);
    int count = int(items.size());
    visible = std::max(1, std::min(std::min(5, std::max(1, count)), std::max(1, int(std::floor(span / 160)))));
    width = std::min(span, std::min(1000.f, std::max(visible * 160.f + 32, std::min(room * .68f, visible * 250.f + 32))));
    cardWidth = std::max(1.f, (width - 32 - std::max(0, visible - 1) * 10) / visible);
    previewHeight = std::max(20.f, std::min(128.f, std::min((cardWidth - 16) * .70f, tall - top * 2 - 100)));
    height = std::max(1.f, std::min(tall - top * 2, previewHeight + 100 + kHeader));
    int x = int(std::lround(info.rcWork.left + (room - width) / 2 * scale)), y = int(std::lround(info.rcWork.top + top * scale));
    (void)x;
    workLeft = LONG(info.rcWork.left + room * scale / 2);  // the strip's middle
    stripY = y;
    // After typing the strip changes width in a fifth of a second, from the middle, as in Oriel's video.
    const bool glide = surface.Visible() && style::Animations() && drawnWidth > 0 && std::fabs(drawnWidth - width) > .5f;
    if (glide) {
        widthFrom = drawnWidth;
        widthAt = FrameClock::PacedTicks();
        FrameClock::Instance().Run(&widthAt, [this](double) {
            if (!Active()) return false;
            float t = std::min(1.f, float(FrameClock::PacedTicks() - widthAt) * float(style::Pace()) / 220.f);
            float k = 1 - (1 - t) * (1 - t) * (1 - t);
            drawnWidth = widthFrom + (width - widthFrom) * k;
            PlaceStrip();
            MoveThumbs();
            Render();
            return t < 1;
        });
    } else {
        FrameClock::Instance().Stop(&widthAt);
        drawnWidth = width;
    }
    ShapeSwitcher(scale, y);
}

void WindowSwitcher::PlaceStrip() {
    const float scale = surface.Scale();
    surface.Place(int(workLeft - std::lround(drawnWidth * scale / 2)), stripY, int(std::lround(drawnWidth * scale)), int(std::lround(height * scale)));
    const auto bounds = D2D1::RectF(0, 0, drawnWidth, height);
    surface.SetInputArea(bounds);
    arrival.Glass(surface, bounds, kRadius, legibility);
}

// The thumbnails follow the cards while the strip changes width (they are DWM's, placed in the window's pixels).
void WindowSwitcher::MoveThumbs() {
    const float scale = surface.Scale(), dx = Shift();
    for (auto& tile : tiles) {
        if (!tile.thumbnail) continue;
        SIZE size{};
        if (FAILED(DwmQueryThumbnailSourceSize(tile.thumbnail, &size)) || size.cx <= 0 || size.cy <= 0) continue;
        float w = tile.image.right - tile.image.left, h = tile.image.bottom - tile.image.top;
        float factor = std::min(w / size.cx, h / size.cy), fw = size.cx * factor, fh = size.cy * factor;
        float left = tile.image.left + dx;
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_RECTDESTINATION;
        properties.rcDestination = RECT{LONG(std::lround((left + (w - fw) / 2) * scale)), LONG(std::lround((tile.image.top + (h - fh) / 2) * scale)),
                                        LONG(std::lround((left + (w + fw) / 2) * scale)), LONG(std::lround((tile.image.top + (h + fh) / 2) * scale))};
        DwmUpdateThumbnailProperties(tile.thumbnail, &properties);
    }
}

D2D1_RECT_F WindowSwitcher::Frame() const {
    if (!frameAt) return frameTo;
    float t = std::min(1.f, float(FrameClock::PacedTicks() - frameAt) * float(style::Pace()) / 150.f);
    float k = 1 - (1 - t) * (1 - t) * (1 - t);
    return D2D1::RectF(frameFrom.left + (frameTo.left - frameFrom.left) * k, frameFrom.top + (frameTo.top - frameFrom.top) * k,
                       frameFrom.right + (frameTo.right - frameFrom.right) * k, frameFrom.bottom + (frameTo.bottom - frameFrom.bottom) * k);
}

void WindowSwitcher::Release() {
    for (auto& tile : tiles)
        if (tile.thumbnail) DwmUnregisterThumbnail(tile.thumbnail);
    tiles.clear();
}

std::wstring WindowSwitcher::NameOf(const AppWindow& window) const {
    for (const auto& app : catalog)
        if ((!window.appId.empty() && app.appId == window.appId) || (!window.executable.empty() && _wcsicmp(app.appId.c_str(), window.executable.c_str()) == 0))
            return app.name;
    return window.title;
}

// The cards around the chosen window; their thumbnails are registered again only when the page moves.
void WindowSwitcher::Page() {
    int count = int(items.size());
    int start = std::max(0, std::min(selected - visible / 2, count - visible));
    if (count == 0) {
        Release();
        first = -1;
        return;
    }
    if (start == first && !tiles.empty()) return;
    Release();
    first = start;
    float scale = surface.Scale();
    for (int i = start; i < std::min(count, start + visible); ++i) {
        Tile tile;
        tile.index = i;
        float x = 16 + (i - start) * (cardWidth + 10);
        float y = kHeader + 4;
        // fewer cards than places after typing: they stand in the middle.
        x += std::max(0, visible - (std::min(count, start + visible) - start)) * (cardWidth + 10) / 2;
        tile.card = D2D1::RectF(x, y, x + cardWidth, y + previewHeight + 76);
        tile.image = D2D1::RectF(x + 8, y + 8 + 28, x + cardWidth - 8, y + 8 + 28 + previewHeight);
        SIZE size{};
        if (FAILED(DwmRegisterThumbnail(surface.Handle(), items[size_t(i)].handle, &tile.thumbnail))) {
            tile.thumbnail = nullptr;
        } else if (SUCCEEDED(DwmQueryThumbnailSourceSize(tile.thumbnail, &size)) && size.cx > 0 && size.cy > 0) {
            float w = tile.image.right - tile.image.left, h = tile.image.bottom - tile.image.top;
            float factor = std::min(w / size.cx, h / size.cy), fw = size.cx * factor, fh = size.cy * factor;
            float left = tile.image.left + Shift();
            DWM_THUMBNAIL_PROPERTIES properties{};
            properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_OPACITY | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
            properties.rcDestination = RECT{LONG(std::lround((left + (w - fw) / 2) * scale)), LONG(std::lround((tile.image.top + (h - fh) / 2) * scale)),
                                            LONG(std::lround((left + (w + fw) / 2) * scale)), LONG(std::lround((tile.image.top + (h + fh) / 2) * scale))};
            properties.opacity = BYTE(255 * (arrival.Running() ? arrival.Head() : 1.f));
            properties.fVisible = TRUE;
            properties.fSourceClientAreaOnly = TRUE;
            DwmUpdateThumbnailProperties(tile.thumbnail, &properties);
        }
        tiles.push_back(tile);
    }
}

void WindowSwitcher::DrawSwitcherTile(ID2D1DeviceContext*& context, auto& brush, float& scale) {
    for (const auto& tile : tiles) {
        const AppWindow& item = items[size_t(tile.index)];
        bool chosen = tile.index == selected;
        if (chosen) {
            // the chosen card's face, sliding over from the card chosen before.
            brush->SetColor(D2D1::ColorF(colour::kSwitcherFace, 0x8A / 255.f));
            context->FillRoundedRectangle(D2D1::RoundedRect(Frame(), kCardRadius, kCardRadius), brush.Get());
        }
        brush->SetColor(D2D1::ColorF(colour::kSwitcherShade, 0x32 / 255.f));
        context->FillRoundedRectangle(D2D1::RoundedRect(tile.image, 9, 9), brush.Get());
        std::wstring source = !item.appId.empty() ? L"shell:AppsFolder\\" + item.appId : item.executable;
        std::wstring identity = !item.appId.empty() ? item.appId : item.executable;
        float middle = (tile.card.left + tile.card.right) / 2;
        if (auto* icon = Icons::Get(context, source, int(26 * scale + .5f), identity))
            context->DrawBitmap(icon, D2D1::RectF(middle - 13, tile.card.top + 8, middle + 13, tile.card.top + 34), 1,
                                D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        if (chosen && item.handle) {
            const auto box = CloseKey(tile);
            if (overClose) {
                brush->SetColor(D2D1::ColorF(colour::kWhite, .16f));
                context->FillRoundedRectangle(D2D1::RoundedRect(box, 12, 12), brush.Get());
            }
            glyphs::Draw(context, "close", material::Text(), D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2), 12);
        }
        if (item.handle && IsIconic(item.handle)) {
            // Minimized: the bar of the window button that did it, as in the dock's previews.
            brush->SetColor(material::Text(.75f));
            context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(middle - 5, tile.card.top + 35, middle + 5, tile.card.top + 37), 1, 1), brush.Get());
        }
        // Without a thumbnail the icon stands in the preview.
        if (!tile.thumbnail) {
            if (auto* big = Icons::Get(context, source, int(38 * scale + .5f), identity)) {
                float cy = (tile.image.top + tile.image.bottom) / 2;
                context->DrawBitmap(big, D2D1::RectF(middle - 19, cy - 19, middle + 19, cy + 19), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            }
        }
        if (!chosen && !style::companionBar) continue;
        float top = tile.image.bottom + 5;
        draw::Label(context, NameOf(item), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                    D2D1::RectF(tile.card.left + 10, top, tile.card.right - 10, top + 16), material::Text(), false);
        draw::Label(context, item.title, 9, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(tile.card.left + 10, top + 16, tile.card.right - 10, top + 29),
                    D2D1::ColorF(colour::kSwitcherInk, 0xE8 / 255.f), false);
    }
    if (style::companionBar && !tiles.empty()) {
        // The light focus frame follows arrows/hover even when the next card has a live DWM preview.
        brush->SetColor(D2D1::ColorF(colour::kSwitcherRing, .83f));
        context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(Frame(), 1, 1), kCardRadius, kCardRadius), brush.Get(), 1.5f);
    }
}

void WindowSwitcher::Render() {
    surface.Draw([&](ID2D1DeviceContext* context) {
        arrival.Content(context, D2D1::RectF(0, 0, drawnWidth, height), kRadius, [&] {
        context->Clear(D2D1::ColorF(colour::kBlack, 0));
        // laid out for the final width, moved to the middle of the width on screen.
        D2D1_MATRIX_3X2_F base;
        context->GetTransform(&base);
        D2D1_MATRIX_3X2_F shifted = base;
        shifted._31 += Shift() * base._11;
        shifted._32 += Shift() * base._12;
        context->SetTransform(shifted);
        frameTo = D2D1::RectF(0, 0, 0, 0);
        for (const auto& tile : tiles)
            if (tile.index == selected) frameTo = tile.card;
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack, 0.f), brush.Put());
        if (!brush) return;
        float scale = surface.Scale();
        // The search line: what was typed, or how to search.
        {
            float field = std::min(width - 48, 360.f);
            D2D1_RECT_F line = D2D1::RectF((width - field) / 2, 10, (width + field) / 2, kHeader);
            brush->SetColor(D2D1::ColorF(colour::kWhite, query.empty() ? .07f : .13f));
            context->FillRoundedRectangle(D2D1::RoundedRect(line, 14, 14), brush.Get());
            glyphs::Draw(context, "dock-search", D2D1::ColorF(colour::kWhite, query.empty() ? .55f : .9f), D2D1::Point2F(line.left + 18, (line.top + line.bottom) / 2), 14);
            std::wstring words;
            if (query.empty()) words = loc::T(L"이름을 입력해서 창 찾기");
            else words = query + L"   " + (items.empty() ? loc::T(L"일치하는 창 없음") : std::to_wstring(items.size()) + L"/" + std::to_wstring(all.size()));
            draw::Label(context, words, 12, query.empty() ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                        D2D1::RectF(line.left + 32, line.top, line.right - 12, line.bottom), D2D1::ColorF(colour::kWhite, query.empty() ? .55f : .95f), false);
        }
        DrawSwitcherTile(context, brush, scale);
        });
    });
}

void WindowSwitcher::Choose(int index) {
    if (index < 0 || index >= int(items.size()) || index == selected) return;
    const D2D1_RECT_F was = Frame();
    const int page = first;
    selected = index;
    Page();
    if (page == first && was.right > was.left && style::Animations()) {
        frameFrom = was;
        frameAt = FrameClock::PacedTicks();
        FrameClock::Instance().Run(&frameAt, [this](double) {
            if (!Active()) return false;
            Render();
            bool going = float(FrameClock::PacedTicks() - frameAt) * float(style::Pace()) < 150.f;
            if (!going) frameAt = 0;
            return going;
        });
    } else {
        FrameClock::Instance().Stop(&frameAt);
        frameAt = 0;
    }
    Render();
}

void WindowSwitcher::Finish(bool commit) {
    if (!Active()) return;
    HWND chosen = commit && selected >= 0 && selected < int(items.size()) ? items[size_t(selected)].handle : nullptr;
    HWND source = origin;
    FrameClock::Instance().Stop(&widthAt);
    FrameClock::Instance().Stop(&frameAt);
    frameAt = 0;
    KillTimer(surface.Handle(), kPulse);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    hooked = nullptr;
    all.clear();  // keyboard routing is no longer active; the selected app receives input immediately
    probing = false;
    if (surface.Visible() && style::companionBar && style::Animations()) LeaveStrip();
    else RetireStrip();
    // WindowActivation.CancelMenu: an Alt release can leave the window that was in front with its menu bar held.
    activation::CancelMenu(source);
    if (chosen && IsWindow(chosen)) ActivateWindow(chosen);
    if (ended) ended();
}

void WindowSwitcher::RetireStrip() {
    FrameClock::Instance().Stop(&exitElapsed);
    exitElapsed = -1;
    arrival.Stop();
    surface.Hide();
    Release();
    items.clear();
    query.clear();
    first = -1;
    drawnWidth = 0;
    surface.SetPresentation(1.f, true);
}

void WindowSwitcher::LeaveStrip() {
    exitHead = arrival.Running() ? arrival.Head() : 1.f;
    arrival.Stop();
    exitElapsed = 0;
    surface.SetPresentation(exitHead, false);
    FrameClock::Instance().Run(&exitElapsed, [this](double dt) {
        exitElapsed += dt * style::Pace();
        const float t = std::clamp(float(exitElapsed / .15), 0.f, 1.f);
        const float eased = t * t * (3.f - 2.f * t);
        const float alpha = exitHead * (1.f - eased);
        // DWM previews are not children of the composition root; fade them alongside the card ink.
        DWM_THUMBNAIL_PROPERTIES pose{};
        pose.dwFlags = DWM_TNP_OPACITY;
        pose.opacity = BYTE(std::lround(255 * alpha));
        for (auto& tile : tiles) if (tile.thumbnail) DwmUpdateThumbnailProperties(tile.thumbnail, &pose);
        surface.SetPresentation(alpha, false);
        RECT window{};
        if (GetWindowRect(surface.Handle(), &window)) {
            const int y = stripY - int(std::lround(6.f * surface.Scale() * eased));
            if (window.top != y)
                SetWindowPos(surface.Handle(), nullptr, window.left, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        }
        if (t < 1) return true;
        RetireStrip();
        return false;
    });
}

int WindowSwitcher::HitTile(float x, float y) const {
    for (const auto& tile : tiles)
        if (x - Shift() >= tile.card.left && x - Shift() < tile.card.right && y >= tile.card.top && y < tile.card.bottom) return tile.index;
    return -1;
}

bool WindowSwitcher::SelectSwitcherItem(WPARAM& wParam) {
    if (wParam != kPulse || !Active()) return false;
    // The Alt release can be missed (an elevated window in front), so it is also looked for here.
    if (!admin::AltHeld()) {
        Finish(true);
        return true;
    }
    bool gone = std::any_of(all.begin(), all.end(), [](const AppWindow& item) { return !IsWindow(item.handle); });
    if (!gone) return true;
    std::vector<AppWindow> left;
    for (const auto& item : all)
        if (IsWindow(item.handle)) left.push_back(item);
    if (left.empty()) {
        Finish(false);
        return true;
    }
    all = left;
    Filter();
    return true;
}

bool WindowSwitcher::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale();
    switch (message) {
    case WM_APP + 1:
        Finish(false);
        return true;
    case WM_TIMER: {
        return SelectSwitcherItem(w);
    }
    case WM_MOUSEMOVE: {
        // Hovering chooses only once the pointer has really moved, so a strip opening under it keeps the key choice.
        POINT now;
        GetCursorPos(&now);
        if (now.x == pointer.x && now.y == pointer.y) return true;
        pointer = now;
        int tile = HitTile(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale);
        if (tile >= 0) Choose(tile);
        const bool over = HitClose(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale) >= 0;
        if (over != overClose) {
            overClose = over;
            Render();
        }
        return true;
    }
    case WM_MBUTTONUP:
        CloseWindowAt(HitTile(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale));
        result = 0;
        return true;
    case WM_LBUTTONUP: {
        result = 0;
        if (const int close = HitClose(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale); close >= 0) {
            CloseWindowAt(close);
            return true;
        }
        int tile = HitTile(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale);
        if (tile >= 0) {
            selected = tile;
            Finish(true);
        }
        result = 0;
        return true;
    }
    case WM_MOUSEWHEEL:
        Navigate(GET_WHEEL_DELTA_WPARAM(w) > 0 ? VK_LEFT : VK_RIGHT);
        result = 0;
        return true;
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK WindowSwitcher::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN)) {
        RECT box;
        GetWindowRect(hooked->surface.Handle(), &box);
        if (!PtInRect(&box, reinterpret_cast<MSLLHOOKSTRUCT*>(l)->pt)) {
            // Posted so the hook does no work of its own.
            PostMessageW(hooked->surface.Handle(), WM_APP + 1, 0, 0);
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

bool WindowSwitcher::CheckSwitcherStrip(const std::wstring& folder, bool& passed, auto& expect, auto& pump,
    const bool& previousMode, auto& strip) {
    strip.probing = true;
    strip.all = {AppWindow{nullptr, L"Notes"}, AppWindow{nullptr, L"Mail"}, AppWindow{nullptr, L"Spotify"}, AppWindow{nullptr, L"Paint"}};
    strip.items = strip.all;
    strip.selected = 0;
    strip.Arrange();
    pump(700);
    const D2D1_RECT_F before = strip.Frame();
    strip.Navigate(VK_RIGHT);
    pump(60);
    const D2D1_RECT_F middle = strip.Frame();
    SaveProbeWindow(strip.Handle(), folder + L"\\native-switcher-slide.png");
    expect(strip.selected == 1, "the arrow chooses the next card");
    expect(middle.left > before.left + 1 && middle.left < strip.frameTo.left - 1, "the frame is between the two cards a moment later");
    pump(250);
    expect(std::fabs(strip.Frame().left - strip.frameTo.left) < .5f, "the frame settles on the chosen card");
    const float wide = strip.drawnWidth;
    for (wchar_t c : std::wstring(L"spot")) strip.Type(c);
    pump(70);
    const float during = strip.drawnWidth;
    SaveProbeWindow(strip.Handle(), folder + L"\\native-switcher-narrowing.png");
    expect(strip.items.size() == 1, "typing narrows the cards to the match");
    expect(during < wide - 1 && during > strip.width + 1, "the strip is still narrowing a moment later");
    pump(300);
    expect(std::fabs(strip.drawnWidth - strip.width) < .5f, "the strip settles at the width of the match");
    SaveProbeWindow(strip.Handle(), folder + L"\\native-switcher-narrowed.png");
    strip.Finish(false);
    expect(!strip.Active(), "cancelling immediately releases keyboard routing");
    if (style::Animations()) {
        expect(strip.surface.Visible() && strip.exitElapsed >= 0, "the outgoing strip lingers for its reference fade");
        SaveProbeWindow(strip.Handle(), folder + L"\\native-switcher-leaving.png");
    }
    pump(800);
    expect(!strip.surface.Visible() && strip.tiles.empty() && !FrameClock::Instance().Running(&strip.exitElapsed),
           "dismissal retires the input, DWM thumbnails and frame subscription");
    style::companionBar = previousMode;
    return passed;
}

bool WindowSwitcher::CheckMotion(std::string& report, const std::wstring& folder) {
    bool passed = true;
    auto expect = [&](bool ok, const char* name) {
        report += std::string(ok ? "PASS " : "FAIL ") + name + "\n";
        passed = ok && passed;
    };
    auto pump = [](int ms) {
        auto until = GetTickCount64() + ULONGLONG(ms);
        MSG message;
        while (GetTickCount64() < until) {
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
            Sleep(4);
        }
    };
    const bool previousMode = style::companionBar;
    style::companionBar = true;
    WindowSwitcher strip;
    return CheckSwitcherStrip(folder, passed, expect, pump, previousMode, strip);
}

}  // namespace otb
