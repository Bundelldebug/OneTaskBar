#include "dock/WindowPreview.h"

#include <algorithm>
#include <cmath>
#include "gfx/FrameClock.h"
#include "shell/AdminSupport.h"
#include "ui/Style.h"

namespace otb {
namespace {
constexpr float kPanelHeight = 255, kRound = 8;
constexpr UINT_PTR kAfterClose = 4;
float Ease(double time, double duration) {
    float t = float(std::clamp(time / duration, 0., 1.));
    return t * t * (3 - 2 * t);
}
D2D1_RECT_F Offset(D2D1_RECT_F r, float x, float y) {
    return {r.left + x, r.top + y, r.right + x, r.bottom + y};
}
D2D1_RECT_F Blend(const D2D1_RECT_F& a, const D2D1_RECT_F& b, float t) {
    return {std::lerp(a.left,b.left,t),std::lerp(a.top,b.top,t),std::lerp(a.right,b.right,t),std::lerp(a.bottom,b.bottom,t)};
}
} // namespace

void WindowPreviews::Unregister(Tile& t) {
    if (t.thumbnail) DwmUnregisterThumbnail(t.thumbnail);
    t.thumbnail = nullptr;
    for (auto& pane : t.panes) {
        if (pane.thumbnail) DwmUnregisterThumbnail(pane.thumbnail);
        pane.thumbnail = nullptr;
    }
}

void WindowPreviews::Bind(Tile& t) {
    if (t.isGroup) {
        for (auto& pane : t.panes) {
            if (FAILED(DwmRegisterThumbnail(surface.Handle(), pane.source, &pane.thumbnail))) pane.thumbnail = nullptr;
        }
        return;
    }
    if (FAILED(DwmRegisterThumbnail(surface.Handle(), t.source, &t.thumbnail))) t.thumbnail = nullptr;
}

float WindowPreviews::TileAlpha(const Tile& t) const {
    return t.alpha * (t.source == closing ? closeFade : 1.f);
}

void WindowPreviews::PaintGlass() {
    auto box = D2D1::RectF(0, 0, width, kPanelHeight);
    arrival.Glass(surface, box, kRound, legibility);
    surface.SetInputArea(box);
}

void WindowPreviews::CancelMotion() {
    for (const auto* k : {&morphKey, &closeKey, &leaveKey}) FrameClock::Instance().Stop(k);
    arrival.Stop();
    progress = leaveFade = closeFade = 1;
    closing = nullptr;
    closingSent = false;
    surface.SetPresentation(1, true);
}

// A Snap Group keeps its panes' pictures when the same windows were shown before.
void WindowPreviews::MatchGroupTile(Tile& t, auto& previous, float direction) {
    auto match = std::find_if(previous.begin(), previous.end(), [&](const Tile& old) {
        if (!old.isGroup || old.panes.size() != t.panes.size()) return false;
        for (size_t k = 0; k < t.panes.size(); ++k)
            if (old.panes[k].source != t.panes[k].source) return false;
        return true;
    });
    if (match != previous.end()) {
        t.from = match->box;
        t.fromAlpha = match->alpha;
        for (size_t k = 0; k < t.panes.size(); ++k) {
            t.panes[k].thumbnail = match->panes[k].thumbnail;
            t.panes[k].sourceSize = match->panes[k].sourceSize;
            match->panes[k].thumbnail = nullptr;
        }
        previous.erase(match);
    } else {
        t.from = Offset(t.box, 18 * direction, 3);
        t.fromAlpha = 0;
        Bind(t);
    }
}

void WindowPreviews::MatchMorphBounds(auto& previous, bool& animate, const float& direction) {
    // Keep the actual image handles for survivors. A quick A -> B -> A finds A even among the fading tiles.
    for (auto& t : tiles) {
        t.to = t.box;
        if (t.isGroup) {
            MatchGroupTile(t, previous, direction);
            continue;
        }
        auto match = std::find_if(previous.begin(), previous.end(), [&](const Tile& old) {return !old.isGroup && old.source == t.source;});
        if (match != previous.end()) {
            t.from = match->box;
            t.fromAlpha = match->alpha;
            t.thumbnail = match->thumbnail;
            t.sourceSize = match->sourceSize;
            match->thumbnail = nullptr;
            previous.erase(match);
        } else {
            t.from = Offset(t.box, 18 * direction, 3);
            t.fromAlpha = 0;
            Bind(t);
        }
    }
    for (auto& t : previous) {
        if (!animate || t.alpha <= .02f || ghosts.size() >= size_t(2 * pageSize + 4)) {
            Unregister(t);
            continue;
        }
        t.from = t.box;
        t.to = Offset(t.box, -15 * direction, 5);
        t.fromAlpha = t.alpha;
        ghosts.push_back(std::move(t));
    }
}

void WindowPreviews::StartMorph(std::vector<Tile> previous, RECT target, float targetWidth) {
    bool wasOpen = surface.Visible();
    targetBox = target;
    GetWindowRect(surface.Handle(), &origin);
    const float scale = surface.Scale();
    bool animate = wasOpen && style::Animations() &&
        (target.bottom - target.top == origin.bottom - origin.top) &&
        MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST) == MonitorFromRect(&origin, MONITOR_DEFAULTTONEAREST);
    if (wasOpen) arrival.Stop();
    toWidth = targetWidth;
    fromWidth = animate ? width : toWidth;
    const float direction = target.left + target.right >= 2 * origin.left + fromWidth * scale ? 1.f : -1.f;
    MatchMorphBounds(previous, animate, direction);
    if (!animate) {
        origin = target;
        if (!wasOpen) arrival.Begin([this] {PaintGlass(); Render(); UpdateThumbnails();});
        PaintMorph(1);
        if (!wasOpen) surface.Show();
        return;
    }
    // Reserve the larger canvas once. Animate only the presentation width and position, not two swap chains at 144 Hz.
    int canvas = int(std::lround(std::max(fromWidth, toWidth) * scale));
    surface.Place(origin.left, origin.top, canvas, target.bottom-target.top);
    currentBox = origin;
    elapsed = 0;
    PaintMorph(0);
    FrameClock::Instance().Run(&morphKey, [this](double dt) {
        elapsed += std::max(0., dt);
        float t = style::Animations() ? Ease(elapsed, .205) : 1;
        PaintMorph(t);
        return t < 1;
    });
}

void WindowPreviews::PaintMorph(float t) {
    progress = t;
    const float priorWidth = width;
    width = std::lerp(fromWidth, toWidth, t);
    LONG x = LONG(std::lround(std::lerp(double(origin.left), double(targetBox.left), double(t))));
    LONG y = LONG(std::lround(std::lerp(double(origin.top), double(targetBox.top), double(t))));
    if (t == 1) {
        surface.Place(targetBox.left, targetBox.top, targetBox.right-targetBox.left, targetBox.bottom-targetBox.top);
        currentBox = targetBox;
        for (auto& g : ghosts) Unregister(g);
        ghosts.clear();
        priorName.clear();
    } else if (x != currentBox.left || y != currentBox.top) {
        SetWindowPos(surface.Handle(), nullptr, x, y, 0, 0, SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
        currentBox.left = x;
        currentBox.top = y;
    }
    auto place = [&](Tile& i, bool discard) {
        i.box = Blend(i.from,i.to,t);
        i.alpha = std::lerp(i.fromAlpha, discard ? 0.f : 1.f, t);
        i.close = D2D1::RectF(i.box.right-24,i.box.top+1,i.box.right,i.box.top+25);
        i.image = D2D1::RectF(i.box.left+4,i.box.top+30,i.box.right-4,i.box.bottom-4);
    };
    for(auto& g:ghosts) place(g,true);
    for(auto& i:tiles) place(i,false);
    back = D2D1::RectF(width-75,9,width-45,35);
    next = D2D1::RectF(width-45,9,width-15,35);
    if (t == 0 || t == 1 || std::abs(priorWidth-width) > .001f) PaintGlass();
    Render();
    UpdateThumbnails();
}

void WindowPreviews::SendClose() {
    if (!closing || closingSent) return;
    closingSent = true;
    DWORD actualPid = 0;
    if (GetWindowThreadProcessId(closing, &actualPid) && actualPid == closingPid) admin::Close(closing);
}

void WindowPreviews::BeginClose(HWND source) {
    if (!IsWindow(source) || source == closing) return;
    SendClose();
    closing = source;
    closingSent = false;
    closeFade = 1;
    GetWindowThreadProcessId(source, &closingPid);
    if (!style::Animations()) {
        SendClose();
        SetTimer(surface.Handle(), kAfterClose, 90, nullptr);
        return;
    }
    // Let the real thumbnail fade before asking its owner to close. If a save dialog vetoes closure,
    // the subsequent layout keeps the tile and brings its opacity back, without faking a disappearing window.
    closeElapsed = 0;
    FrameClock::Instance().Run(&closeKey, [this](double dt) {
        closeElapsed += std::max(0., dt);
        const float t = style::Animations() ? Ease(closeElapsed, .115) : 1;
        closeFade = 1.f - .88f * t;
        Render();
        UpdateThumbnails();
        if (t == 1) {
            SendClose();
            SetTimer(surface.Handle(), kAfterClose, 90, nullptr);
        }
        return t < 1;
    });
}

void WindowPreviews::Disappear() {
    if (!surface.Visible() || !style::Animations()) {Close(); return;}
    if (FrameClock::Instance().Running(&leaveKey)) return;
    FrameClock::Instance().Stop(&morphKey);
    leaveElapsed = 0;
    FrameClock::Instance().Run(&leaveKey, [this](double dt) {
        leaveElapsed += std::max(0., dt);
        leaveFade = style::Animations() ? 1 - Ease(leaveElapsed, .105) : 0;
        surface.SetPresentation(leaveFade, false);
        UpdateThumbnails();
        if (leaveFade <= 0) {Close(); return false;}
        return true;
    });
}
} // namespace otb
