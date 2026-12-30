#include "desktop/FullscreenMedia.h"
#include "gfx/Colours.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "gfx/Surface.h"
#include "ui/ArtworkPalette.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"
#include <cmath>

namespace otb {
namespace {
constexpr double kPillMs = 280;
constexpr int kToggle = 920, kClock = 925, kSource = 930, kNotice = 950;
}

void FullscreenMedia::AnimatePill(bool expand, float shift) {
    pillFrom = pillExpand;
    pillOpen = expand;
    pillTime = FrameClock::Milliseconds();
    pillShift = shift;
    if (style::Animations()) frame_timer::Start(surface->Handle(), kPillTimer);
    StepPill();
}

void FullscreenMedia::StepPill() {
    const float t = style::Animations() ? std::min(1.f, float((FrameClock::Milliseconds() - pillTime) / kPillMs)) : 1.f;
    pillExpand = pillFrom + (float(pillOpen) - pillFrom) * (1 - std::pow(1 - t, 3.f));
    if (t >= 1) {
        frame_timer::Stop(surface->Handle(), kPillTimer);
        pillShift = 0;
    }
    if (Visible()) Paint();
}

void FullscreenMedia::TurnPill(int direction) {
    const int n = int(hubRows.size()) + int(media.active);
    if (n < 2) return AnimatePill(pillOpen, pillShift);
    int current = int(hubRows.size());
    for (size_t i = 0; i < hubRows.size(); ++i)
        if (hubRows[i].key == pillKey) current = int(i);
    const int next = (current + direction + n) % n;
    pillKey = next == int(hubRows.size()) ? L"" : hubRows[next].key;
    pillExpand = 0;
    Pace();
    AnimatePill(false, direction * (target > .5 ? 260.f : 90.f));
}

bool FullscreenMedia::PillInput(UINT message, float x, float y) {
    if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE) {
        if (pillHeld) {
            pillHeld = false;
            AnimatePill(pillOpen, 0);
        }
        return false;
    }
    const bool settled = target == 0 ? open < .05 : open > .95;
    if (message == WM_LBUTTONDOWN && settled && since >= kArrive && pillBounds.right > pillBounds.left &&
        x >= pillBounds.left && x <= pillBounds.right && y >= pillBounds.top && y <= pillBounds.bottom) {
        // The player's timeline keeps its own drag.
        if (target > .5 && media.active && pillKey.empty() &&
            player.Down((x - playerAt.x) / playerZoom, (y - playerAt.y) / playerZoom, media))
            return HandleSeekRelease();
        frame_timer::Stop(surface->Handle(), kPillTimer);
        pillStartX = x;
        pillStartY = y;
        pillHeld = true;
        down = Hit(x, y);
        SetCapture(surface->Handle());
        return true;
    }
    if (!pillHeld) return false;
    const float dx = x - pillStartX, dy = y - pillStartY;
    const float distance = std::abs(dx) >= std::abs(dy) ? dx : dy;
    if (message == WM_MOUSEMOVE) {
        const float reach = target > .5 ? 260.f : 128.f;
        pillShift = std::clamp(distance, -reach, reach);
        Paint();
        return true;
    }
    if (message != WM_LBUTTONUP) return false;
    const int id = down;
    down = kNone;
    pillHeld = false;
    ReleaseCapture();
    if (std::abs(distance) > (target > .5 ? 60 : 36)) TurnPill(distance < 0 ? 1 : -1);
    else if (std::abs(distance) > 6 || id != Hit(x, y)) AnimatePill(pillOpen, pillShift);
    else {
        pillShift = 0;
        if (target > .5 && (id == kNone || id == kToggle)) {
            Paint();
        } else if (id == kNone || id == kToggle) {
            if (pillKey.empty()) Aim(false);
            else AnimatePill(!pillOpen, 0);
        } else {
            AnimatePill(pillOpen, 0);
            Press(id);
        }
    }
    return true;
}

void FullscreenMedia::PillPress(int id) {
    if (probe) return;
    for (const auto& entry : liveItems) {
        if (activity::Key(entry) != pillKey) continue;
        auto item = entry;
        if (id == kNotice) activity::OpenItem(item);
        else if (id == kNotice + 1) activity::DismissItem(item);
        else if (id >= kSource) live_view::Invoke(item, live_view::Action(id - kSource));
        else if (id >= kClock) activity::ControlItem(item, activity::Control(id - kClock));
        if (Visible()) {
            RefreshHub();
            Paint();
        }
        return;
    }
}

void FullscreenMedia::DrawBackCards(ID2D1DeviceContext* c, const D2D1_RECT_F& front, float radius, float offset, float scale) {
    const int depth = std::min(2, int(hubRows.size()) + int(media.active) - 1);
    if (depth <= 0) return;
    // Everything but the front card's own place: that one may let the wallpaper through.
    Com<ID2D1RectangleGeometry> all;
    Com<ID2D1RoundedRectangleGeometry> hole;
    Com<ID2D1GeometryGroup> outside;
    auto* factory = Graphics::Instance().D2DFactory();
    factory->CreateRectangleGeometry(D2D1::RectF(-width, -height, width * 2, height * 2), all.Put());
    factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(front, radius, radius), hole.Put());
    ID2D1Geometry* both[] = {all.Get(), hole.Get()};
    if (!all || !hole || FAILED(factory->CreateGeometryGroup(D2D1_FILL_MODE_ALTERNATE, both, 2, outside.Put()))) return;
    Com<ID2D1SolidColorBrush> brush;
    c->CreateSolidColorBrush(D2D1::ColorF(0u), brush.Put());
    if (!brush) return;
    c->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outside.Get()), nullptr);
    for (int i = depth; i > 0; --i) {
        const float back = (i - std::min(1.f, std::abs(offset) / (100 * scale))) * scale;
        const auto box = D2D1::RectF(front.left + back * 14, front.top - back * 8, front.right - back * 14, front.bottom - back * 9);
        brush->SetColor(D2D1::ColorF(i == 1 ? colour::kStackDotOn : colour::kStackDot, .89f));
        c->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    }
    c->PopLayer();
}

// One activity on its card, laid out in the pill's units and drawn `scale` times as large; `e` goes from the pill's
// two lines (0) to the activity's own card (1).
void FullscreenMedia::DrawActivityFace(ID2D1DeviceContext* c, const companion::Row& row, const D2D1_RECT_F& box, float scale, float e, float alpha) {
    const auto* item = row.source >= 0 && size_t(row.source) < liveItems.size() ? &liveItems[row.source] : nullptr;
    const auto card = D2D1::RectF(0, 0, (box.right - box.left) / scale, (box.bottom - box.top) / scale);
    const float radius = 42 - 14 * e;
    Com<ID2D1SolidColorBrush> brush;
    c->CreateSolidColorBrush(item ? live_view::Background(*item) : D2D1::ColorF(colour::kStackGround, .97f), brush.Put());
    if (!brush) return;
    D2D1_MATRIX_3X2_F before;
    c->GetTransform(&before);
    c->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), alpha), nullptr);
    c->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(box.left, box.top) * before);
    c->FillRoundedRectangle(D2D1::RoundedRect(card, radius, radius), brush.Get());
    const bool clock = item && (item->kind == activity::Kind::Timer || item->kind == activity::Kind::Stopwatch);
    const bool own = item && (clock || item->notice || activity::Live(item->kind));
    const bool ready = e > .95f && (pillOpen || target > .5) && alpha > .9f;
    auto within = [&](float opacity, const std::function<void()>& body) {
        c->PushLayer(D2D1::LayerParameters1(card, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity), nullptr);
        body();
        c->PopLayer();
    };
    auto add = [&](const D2D1_RECT_F& r, int id) {
        if (ready) spots.push_back({D2D1::RectF(box.left + r.left * scale, box.top + r.top * scale, box.left + r.right * scale, box.top + r.bottom * scale), id});
    };
    if (own && e > .5f) within(2 * e - 1, [&] {
        if (clock) live_view::ClockCard(c, *item, card, 1, [&](const auto& r, auto action) { add(r, kClock + int(action)); });
        else if (item->notice) live_view::ExternalCard(c, *item, card, 1, [&](const auto& r, bool show) { add(r, kNotice + int(!show)); });
        else live_view::SourceCard(c, *item, card, [&](const auto& r, auto action) { add(r, kSource + int(action)); });
    });
    if (!own || e < .75f) within(own ? std::min(1.f, (.75f - e) * 4) : 1.f, [&] {
        const float x = 40, y = card.bottom / 2;
        const auto ink = item ? live_view::Ink(*item) : D2D1::ColorF(colour::kWhite, 1);
        if (item) live_view::Icon(c, *item, D2D1::RectF(x - 21, y - 21, x + 21, y + 21));
        else glyphs::Draw(c, row.glyph.empty() ? "notification" : row.glyph.c_str(), ink, D2D1::Point2F(x, y), 30);
        draw::Label(c, row.title, 16 + 4 * e, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x + 34, y - 25 - e * 10, card.right - 24, y), ink, false);
        draw::Label(c, row.detail, 14 + 3 * e, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x + 34, y, card.right - 24, y + 24 + e * 12), ink, false);
        if (row.progress >= 0) {
            brush->SetColor(ink);
            c->FillRectangle(D2D1::RectF(x + 34, card.bottom - 15, x + 34 + (card.right - x - 64) * float(std::clamp(row.progress, 0., 1.)), card.bottom - 12), brush.Get());
        }
    });
    c->SetTransform(before);
    c->PopLayer();
}

bool FullscreenMedia::DrawStack(ID2D1DeviceContext* c, D2D1_RECT_F& pill, D2D1_RECT_F& big, float progress) {
    pillBounds = {};
    if (!hubEnabled || hubRows.empty()) return false;
    if (!media.active && pillKey.empty()) pillKey = hubRows.front().key;
    const auto row = std::find_if(hubRows.begin(), hubRows.end(), [&](const auto& r) { return r.key == pillKey; });
    const float t = pillHeld ? 0 : std::min(1.f, float((FrameClock::Milliseconds() - pillTime) / kPillMs));
    const float offset = pillShift * (1 - t) * (1 - t) * (1 - t);
    auto mix = [&](float a, float b) { return a + (b - a) * progress; };
    const bool front = row != hubRows.end();
    // Folded, an opened activity grows out of the pill; on the open screen it takes the player's width.
    const float e = front ? std::max(pillExpand, progress) : 0.f;
    if (front) {
        const float grow = std::min(26.f, std::max(0.f, pill.left - 12)) * pillExpand;
        pill = D2D1::RectF(pill.left - grow, pill.top - 66 * pillExpand, pill.right + grow, pill.bottom);
        // Never narrower than the pill, however little room the player had.
        const float across = (big.left + big.right) / 2, middle = (big.top + big.bottom) / 2;
        const float wide = std::max(big.right - big.left, pill.right - pill.left), half = wide / 432 * 75;
        big = D2D1::RectF(across - wide / 2, middle - half, across + wide / 2, middle + half);
    }
    const float scale = front ? mix(1, (big.right - big.left) / 432) : mix(1, (big.right - big.left) / 400);
    for (auto* box : {&pill, &big}) {
        box->left += offset;
        box->right += offset;
    }
    pillBounds = D2D1::RectF(mix(pill.left, big.left), mix(pill.top, big.top), mix(pill.right, big.right), mix(pill.bottom, big.bottom));
    const float radius = front ? (42 - 14 * e) * scale : mix(42, 22 * scale);
    DrawBackCards(c, pillBounds, radius, offset, mix(1, 1.4f));
    const float shown = std::clamp(1 - std::abs(offset) / mix(300, 640), 0.f, 1.f);
    if (front) {
        spots.push_back({pillBounds, kToggle});
        DrawActivityFace(c, *row, pillBounds, scale, e, shown);
        return true;
    }
    if (progress > 0) {
        // The open player stands on a card of its own here, as the ones behind it do.
        const auto ground = media.cover ? tone : ArtworkPalette::Neutral().background;
        Com<ID2D1SolidColorBrush> brush;
        c->CreateSolidColorBrush(D2D1::ColorF(ground.r, ground.g, ground.b, .94f * progress), brush.Put());
        if (brush) c->FillRoundedRectangle(D2D1::RoundedRect(pillBounds, radius, radius), brush.Get());
    }
    return false;
}
}
