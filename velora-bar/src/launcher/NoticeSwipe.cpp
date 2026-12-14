#include "launcher/NoticePanel.h"

#include <algorithm>
#include <cmath>

#include "gfx/FrameClock.h"
#include "ui/Motion.h"

namespace otb {

// Horizontal dismissal is identical in the center and Home.
bool notice_card::SwipeCommits(float distance, float velocity, float width) {
    float reach = std::max(64.f, std::min(120.f, width * .28f));
    return std::abs(distance) >= reach || (std::abs(distance) >= 32 && std::abs(velocity) > .7f && (distance > 0) == (velocity > 0));
}
bool NoticePanel::UpdateSwipeDrag(UINT& message, float& dy, float& dx) {
    if (message == WM_MOUSEMOVE) {
        if (!input::LeftPressed()) {
            if (swipe.dragging) Settle(false);
            else swipe = Swipe{};
            return false;
        }
        if (!swipe.dragging) {
            if (std::abs(dy) > 12 && std::abs(dy) > std::abs(dx)) {
                swipe = Swipe{};
                return false;
            }
            if (std::abs(dx) < 12 || std::abs(dx) < std::abs(dy) * 1.2f) return false;
            swipe.dragging = true;
            ResetPresses();  // the card is no longer being clicked
            SetCapture(surface.Handle());
        }
        ULONGLONG now = GetTickCount64();
        if (now > swipe.lastAt) {
            swipe.velocity = (dx - swipe.lastOffset) / float(now - swipe.lastAt);
            swipe.lastAt = now;
            swipe.lastOffset = dx;
        }
        swipe.offset = dx;
        Render();
        return true;
    }
    if (message != WM_LBUTTONUP) return false;
    if (!swipe.dragging) {
        swipe = Swipe{};
        return false;
    }
    if (GetCapture() == surface.Handle()) ReleaseCapture();
    // A pause before letting go is no flick.
    if (GetTickCount64() - swipe.lastAt > 100) swipe.velocity = 0;
    Settle(notice_card::SwipeCommits(swipe.offset, swipe.velocity, swipe.width));
    return true;
}

bool NoticePanel::SwipePointer(UINT message, float x, float y) {
    if (swipe.settling) return false;
    if (message == WM_LBUTTONDOWN) {
        swipe = Swipe{};
        for (const auto& [rect, id] : hits)
            if (x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom) {
                swipe.id = id;
                swipe.width = rect.right - rect.left;
                swipe.origin = D2D1::Point2F(x, y);
                swipe.targets = Targets(id);
                swipe.lastAt = GetTickCount64();
                break;
            }
        return false;  // a click still goes through
    }
    if (!swipe.id) return false;
    float dx = x - swipe.origin.x, dy = y - swipe.origin.y;
    return UpdateSwipeDrag(message, dy, dx);
}

void NoticePanel::Settle(bool remove) {
    swipe.dragging = false;
    swipe.settling = true;
    swipe.remove = remove;
    swipe.from = swipe.offset;
    swipe.to = remove ? (swipe.offset < 0 ? -1.f : 1.f) * std::max(100.f, swipe.width + 28) : 0.f;
    swipe.elapsed = 0;
    // Its own clock: the panel's motion keeps the one keyed by the panel.
    FrameClock::Instance().Run(&swipe, [this](double seconds) {
        if (!swipe.settling) return false;
        swipe.elapsed += motion_enabled ? seconds : 1;
        double span = swipe.remove ? .19 : .23;
        double t = std::min(1.0, swipe.elapsed / span);
        swipe.offset = swipe.from + (swipe.to - swipe.from) * float(SpringPosition(t, 1));
        if (t >= 1) {
            if (swipe.remove && feed)
                for (UINT32 target : swipe.targets) feed->Remove(target);
            swipe = Swipe{};
        }
        if (surface.Visible()) Render();
        return swipe.settling;
    });
}

void NoticePanel::Swiped(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& card, const std::function<void()>& body) {
    if (id != swipe.id || (!swipe.dragging && !swipe.settling)) {
        body();
        return;
    }
    // Held by notification: after the list changed, the id may stand for another card.
    if (Targets(id) != swipe.targets) {
        body();
        return;
    }
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Translation(swipe.offset, 0) * before);
    float opacity = std::max(.18f, 1 - std::abs(swipe.offset) / std::max(1.f, card.right - card.left) * .7f);
    if (swipe.settling && swipe.remove) opacity *= float(std::max(0.0, 1 - swipe.elapsed / .17));
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity),
                       nullptr);
    body();
    context->PopLayer();
    context->SetTransform(before);
}

void NoticePanel::ProbeSwipe(float offset) {
    if (hits.empty()) return;
    swipe = Swipe{};
    swipe.id = hits.front().second;
    swipe.width = hits.front().first.right - hits.front().first.left;
    swipe.targets = Targets(swipe.id);
    swipe.dragging = true;
    swipe.offset = offset;
    Render();
}

}  // namespace otb
