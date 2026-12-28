#include "desktop/FullscreenMedia.h"
#include "gfx/Surface.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"
#include <cmath>

namespace otb {
namespace {
constexpr UINT_PTR kMotion = 92;
constexpr int kToggle = 920, kClock = 925, kSource = 930, kNotice = 950;
}

void FullscreenMedia::AnimatePill(bool expand, float shift) {
    pillFrom = pillExpand;
    pillOpen = expand;
    pillTime = GetTickCount64();
    pillShift = shift;
    if (style::Animations()) SetTimer(surface->Handle(), kMotion, 16, nullptr);
    StepPill();
}

void FullscreenMedia::StepPill() {
    const float t = style::Animations() ? std::min(1.f, (GetTickCount64() - pillTime) / 280.f) : 1.f;
    pillExpand = pillFrom + (float(pillOpen) - pillFrom) * (1 - std::pow(1 - t, 3.f));
    if (t >= 1) {
        KillTimer(surface->Handle(), kMotion);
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
    AnimatePill(false, direction * 90.f);
}

bool FullscreenMedia::PillInput(UINT message, float x, float y) {
    if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE) {
        if (pillHeld) {
            pillHeld = false;
            AnimatePill(pillOpen, 0);
        }
        return false;
    }
    if (message == WM_LBUTTONDOWN && target == 0 && open < .05 && pillBounds.right > pillBounds.left &&
        x >= pillBounds.left && x <= pillBounds.right && y >= pillBounds.top && y <= pillBounds.bottom) {
        KillTimer(surface->Handle(), kMotion);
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
        pillShift = std::clamp(distance, -128.f, 128.f);
        Paint();
        return true;
    }
    if (message != WM_LBUTTONUP) return false;
    const int id = down;
    down = kNone;
    pillHeld = false;
    ReleaseCapture();
    if (std::abs(distance) > 36) TurnPill(distance < 0 ? 1 : -1);
    else if (std::abs(distance) > 6 || id != Hit(x, y)) AnimatePill(pillOpen, pillShift);
    else {
        pillShift = 0;
        if (id == kNone || id == kToggle) {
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

bool FullscreenMedia::DrawStack(ID2D1DeviceContext* c, D2D1_RECT_F& pill, float progress) {
    pillBounds = {};
    if (!hubEnabled || progress > .001f || hubRows.empty()) return false;
    if (!media.active && pillKey.empty()) pillKey = hubRows.front().key;
    const auto row = std::find_if(hubRows.begin(), hubRows.end(), [&](const auto& r) { return r.key == pillKey; });
    const float t = pillHeld ? 0 : std::min(1.f, (GetTickCount64() - pillTime) / 280.f);
    const float offset = pillShift * (1 - t) * (1 - t) * (1 - t);
    const float e = row == hubRows.end() ? 0.f : pillExpand;
    const float grow = std::min(26.f, std::max(0.f, pill.left - 12)) * e;
    pill.top -= 66 * e;
    pill.left -= grow;
    pill.right += grow;
    Com<ID2D1SolidColorBrush> brush;
    c->CreateSolidColorBrush(D2D1::ColorF(0u), brush.Put());
    if (!brush) return false;
    const int depth = std::min(2, int(hubRows.size()) + int(media.active) - 1);
    for (int i = depth; i > 0; --i) {
        const float back = i - std::min(1.f, std::abs(offset) / 100);
        const float inset = back * 14;
        auto box = D2D1::RectF(pill.left + inset, pill.top - back * 8, pill.right - inset, pill.bottom - back * 9);
        brush->SetColor(D2D1::ColorF(i == 1 ? 0x526078 : 0x8793a6, .89f));
        c->FillRoundedRectangle(D2D1::RoundedRect(box, 40, 40), brush.Get());
    }
    pill.left += offset;
    pill.right += offset;
    pillBounds = pill;
    if (row == hubRows.end()) return false;
    const float radius = 42 - 14 * e;
    const auto* item = row->source >= 0 && size_t(row->source) < liveItems.size() ? &liveItems[row->source] : nullptr;
    brush->SetColor(item ? live_view::Background(*item) : D2D1::ColorF(0x182137, .97f));
    c->FillRoundedRectangle(D2D1::RoundedRect(pill, radius, radius), brush.Get());
    spots.push_back({pill, kToggle});
    const bool clock = item && (item->kind == activity::Kind::Timer || item->kind == activity::Kind::Stopwatch);
    const bool card = item && (clock || item->notice || activity::Live(item->kind));
    if (card && e > .5f) {
        const float a = 2 * e - 1;
        auto add = [&](const auto& rect, int id) { if (pillOpen && e > .95f) spots.push_back({rect, id}); };
        c->PushLayer(D2D1::LayerParameters1(pill, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), a), nullptr);
        if (clock) live_view::ClockCard(c, *item, pill, 1, [&](const auto& r, auto action) { add(r, kClock + int(action)); });
        else if (item->notice) live_view::ExternalCard(c, *item, pill, 1, [&](const auto& r, bool show) { add(r, kNotice + int(!show)); });
        else live_view::SourceCard(c, *item, pill, [&](const auto& r, auto action) { add(r, kSource + int(action)); });
        c->PopLayer();
    }
    if (!card || e < .75f) {
        const float a = card ? std::min(1.f, (.75f - e) * 4) : 1;
        const float x = pill.left + 40, y = (pill.top + pill.bottom) / 2;
        c->PushLayer(D2D1::LayerParameters1(pill, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), a), nullptr);
        const auto ink = item ? live_view::Ink(*item) : D2D1::ColorF(1,1,1,1);
        if (item) live_view::Icon(c, *item, D2D1::RectF(x-21,y-21,x+21,y+21));
        else glyphs::Draw(c, row->glyph.c_str(), ink, D2D1::Point2F(x,y), 30);
        draw::Label(c, row->title, 16 + 4 * e, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                    D2D1::RectF(x+34,y-25-e*10,pill.right-24,y), ink, false);
        draw::Label(c, row->detail, 14 + 3 * e, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                    D2D1::RectF(x+34,y,pill.right-24,y+24+e*12), ink, false);
        if (row->progress >= 0) {
            brush->SetColor(ink);
            c->FillRectangle(D2D1::RectF(x+34,pill.bottom-15,x+34+(pill.right-x-64)*float(std::clamp(row->progress,0.,1.)),pill.bottom-12),brush.Get());
        }
        c->PopLayer();
    }
    return true;
}
}
