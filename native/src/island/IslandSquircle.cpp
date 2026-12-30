// The squircle island (SquircleIsland), copied from the owner's One UI phone videos: a black squircle pill with the cover
// or the activity's tile and its words at the right, slivers beside it for the activities before and after, a split
// into two blobs when it changes, and a card that drops below, turns to the cover's dark glass and fills in.
#include "island/Island.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "gfx/FrameClock.h"
#include "ui/MediaCard.h"
#include "ui/LiveActivityView.h"

#include <algorithm>
#include <cmath>

#include "island/IslandParts.h"
#include "system/AudioWatcher.h"
#include "ui/ArtworkPalette.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Shapes.h"
#include "ui/Headline.h"
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {

using namespace island;

namespace {

D2D1_COLOR_F Rgb(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }
D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(colour::kWhite, alpha); }

float Smooth(double t) {
    float k = float(std::clamp(t, 0.0, 1.0));
    return k * k * (3 - 2 * k);
}

D2D1_COLOR_F Blend(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float k) {
    return D2D1::ColorF(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, a.a + (b.a - a.a) * k);
}

// The phone's outlines are soft: a corner that reaches half the height is a plain round end, as the Dynamic Island's
// pill, and larger shapes turn on a gentle superellipse.
constexpr double kSoft = headline::kCurve, kTile = headline::kCurve;

Com<ID2D1Geometry> Outline(const D2D1_RECT_F& box, float radius) {
    float half = std::min(box.right - box.left, box.bottom - box.top) / 2;
    Com<ID2D1Geometry> shape;
    auto path = Squircle(box, std::min(radius, half), kSoft);
    if (path) path->QueryInterface(__uuidof(ID2D1Geometry), reinterpret_cast<void**>(shape.Put()));
    return shape;
}

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    if (box.right - box.left < 1 || box.bottom - box.top < 1) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    auto shape = Outline(box, radius);
    if (brush && shape) context->FillGeometry(shape.Get(), brush.Get());
}

// The tile of a cover or an activity: a squircle even when it is as tall as the pill.
void Tile(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    auto shape = Squircle(box, radius, kTile);
    if (brush && shape) context->FillGeometry(shape.Get(), brush.Get());
}

// The cover filling `box`, as a squircle.
void Art(ID2D1DeviceContext* context, ID2D1Bitmap* bitmap, const D2D1_RECT_F& box, float radius, float opacity = 1) {
    auto shape = Squircle(box, radius, kTile);
    if (!shape) return;
    if (!bitmap) {
        Tile(context, box, radius, Rgb(colour::kCoverPlaceholder, opacity));
        return;
    }
    auto size = bitmap->GetSize();
    Com<ID2D1BitmapBrush> brush;
    if (FAILED(context->CreateBitmapBrush(bitmap, brush.Put()))) return;
    float w = box.right - box.left, h = box.bottom - box.top, scale = std::max(w / size.width, h / size.height);
    brush->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                        D2D1::Matrix3x2F::Translation(box.left + (w - size.width * scale) / 2, box.top + (h - size.height * scale) / 2));
    brush->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    brush->SetOpacity(opacity);
    context->FillGeometry(shape.Get(), brush.Get());
}

UINT TileColour(activity::Kind kind) { return activity::Colour(kind); }

}  // namespace

D2D1_RECT_F Island::SquircleTarget(const Content& of) const {
    float width = kIdleWidth, height = kHeight, top = kTopInset;
    switch (of.kind) {
    case Kind::Idle:
        break;
    case Kind::Compact:
        width = of.source == Source::Media ? kSquircleMediaWidth : kSquirclePillWidth;
        height = kSquirclePillHeight;
        break;
    case Kind::Volume:
    case Kind::Charge:
        width = kLevelWidth;
        height = kLevelHeight;
        break;
    case Kind::Card:
        width = of.source == Source::Media ? kSquircleCardWidth : kSquircleActivityWidth;
        height = CardHeight(of.source) + float(DeckHeaders()) * 30;
        top = kSquircleCardTop;
        break;
    case Kind::Notice:
        width = kNoticeWidth;
        height = kNoticeHeight;
        break;
    }
    if (of.kind == Kind::Idle || of.kind == Kind::Compact) {
        top = std::max(1.f, (SafeAreaHeight() - height) / 2);
    }
    float left = (416.f - width) / 2;
    return D2D1::RectF(left, top, left + width, top + height);
}

bool Island::Sliver(int side, D2D1_RECT_F& box) const {
    // The activities before the pill's one show as a "(" at its left, those after as a ")" at its right.
    if (content.kind != Kind::Compact) return false;
    auto list = Ordered();
    size_t at = std::find(list.begin(), list.end(), content.source) - list.begin();
    if (at >= list.size() || (side < 0 ? at == 0 : at + 1 >= list.size())) return false;
    float middle = (to.top + to.bottom) / 2;
    box = side < 0 ? D2D1::RectF(to.left - 8, middle - 9, to.left - 2, middle + 9) : D2D1::RectF(to.right + 2, middle - 9, to.right + 8, middle + 9);
    return true;
}

void Island::Step_(int side) {
    auto list = Ordered();
    size_t at = std::find(list.begin(), list.end(), content.source) - list.begin();
    if (at >= list.size() || (side < 0 ? at == 0 : at + 1 >= list.size())) return;
    preferred = list[at + side];
    Rearrange();
}

void Island::ReadTone() {
    if (toneOf == media.cover.Get() && toneKnown) return;
    toneOf = media.cover.Get();
    toneKnown = true;
    ArtworkPalette palette = ArtworkPalette::Read(media.cover.Get());
    tone = palette.background;
    rim = palette.dominant;
    accent = palette.progress;
}

D2D1_COLOR_F Island::RimColour(Source source) const {
    const auto* item = Activity(source);
    return source == Source::Media ? rim : Rgb(item ? TileColour(item->kind) : colour::kRimBlue);
}

void Island::DrawCurrentSource(ID2D1DeviceContext*& context, auto& now, float& words, float& leaving, float& radius,
    D2D1_COLOR_F& face, auto& draw) {
    // The rim in the cover's colour and the slivers come after the words.
    float dress = now.kind == Kind::Compact ? Smooth((contentAge - .26) / .15) : 0;
    Fill(context, current, radius, face);
    if (auto edge = Outline(current, radius)) SoftEdge(context, edge.Get(), surface.Scale());
    // Coming back from a larger shape the rim is there from the start; only out of the bare pill does it wait.
    const float lit = now.kind != Kind::Compact ? 0.f : before.kind == Kind::Idle ? dress : Smooth(contentAge / .08);
    if (!pressed) headline::Rim(context, current, radius, RimColour(now.source), lit);
    if (dress > 0) {
        for (int side : {-1, 1}) {
            D2D1_RECT_F box;
            if (!Sliver(side, box)) continue;
            Com<ID2D1SolidColorBrush> ink;
            context->CreateSolidColorBrush(colour::Of(colour::kIslandTrack, .92f * dress), ink.Put());
            Com<ID2D1PathGeometry> arc;
            Graphics::Instance().D2DFactory()->CreatePathGeometry(arc.Put());
            Com<ID2D1GeometrySink> sink;
            if (!ink || !arc || FAILED(arc->Open(sink.Put()))) continue;
            float x = side < 0 ? box.right - 1 : box.left + 1;
            sink->BeginFigure(D2D1::Point2F(x, box.top + 1), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(x + side * 7.f, (box.top + box.bottom) / 2), D2D1::Point2F(x, box.bottom - 1)));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            context->DrawGeometry(arc.Get(), ink.Get(), 2.6f);
        }
    }
    if (leaving > 0 && before.kind != Kind::Idle && contentAge < .1) {
        draw(before, from, leaving, current, radius);
        spots.clear();
    }
    draw(now, to, words, current, radius);
}

void Island::DrawSquircleContent(ID2D1DeviceContext*& context, auto& now, auto& what, const D2D1_RECT_F& box,
    float& opacity, const D2D1_RECT_F& within, float& corner) {
    if (opacity <= 0 || what.kind == Kind::Idle) return;
    auto clip = Outline(within, std::min(corner, (within.bottom - within.top) / 2));
    if (!clip) return;
    content = what;
    Soft(context, (1 - opacity) * 6, opacity, clip.Get(), [&] {
        switch (what.kind) {
        case Kind::Compact:
            SquircleCompact(context, box);
            break;
        case Kind::Volume:
        case Kind::Charge:
            DrawLevel(context, box);
            break;
        case Kind::Card:
            if (what.source == Source::Media) SquircleCard(context, box);
            else DrawActivityCard(context, box);
            break;
        case Kind::Notice:
            DrawNotice(context, box);
            break;
        default:
            break;
        }
    });
    content = now;
}

void Island::RenderWholeSquircle(ID2D1DeviceContext*& context, auto& now, float& leaving, float& radius, auto& draw) {
    // Two blobs: the old one gives way from its side while the new one grows from the other.
    float k = Smooth((contentAge - .03) / .3), bell = std::sin(3.14159f * k);
    D2D1_RECT_F whole = current;
    whole.left -= 7 * bell;
    whole.right += 7 * bell;
    float width = whole.right - whole.left, gap = 4 * std::min(1.f, bell * 3);
    float share = (width - gap) * k;
    D2D1_RECT_F fresh = whole, old = whole;
    if (swapDirection > 0) {
        old.right = whole.right - share - gap;
        fresh.left = whole.right - share;
    } else {
        old.left = whole.left + share + gap;
        fresh.right = whole.left + share;
    }
    Fill(context, old, radius, Rgb(colour::kBlack));
    Fill(context, fresh, radius, Rgb(colour::kBlack));
    headline::Rim(context, old, std::min(radius, (old.right - old.left) / 2), RimColour(before.source), 1 - k);
    headline::Rim(context, fresh, std::min(radius, (fresh.right - fresh.left) / 2), RimColour(now.source), std::min(1.f, k * 3));
    draw(before, from, leaving, old, radius);
    draw(now, to, Smooth((contentAge - .24) / .16), contentAge > .3 ? current : fresh, radius);
    spots.clear();
    return;
}

void Island::RenderSquircle(ID2D1DeviceContext* context) {
    ReadTone();
    if (DeckMotion()) {
        RenderDeck(context);
        return;
    }
    const Content now = content;
    float words = Smooth((contentAge - (now.kind == Kind::Card ? .24 : before.kind == Kind::Card ? .1 : .14)) / .16);
    float leaving = 1 - Smooth(contentAge / .1);
    bool swapping = now.kind == Kind::Compact && before.kind == Kind::Compact && swapDirection != 0 && contentAge < .36 && style::Animations();
    float radius = now.kind == Kind::Card ? kSquircleCardRadius : now.kind == Kind::Notice ? 29.f : (current.bottom - current.top) / 2;
    if (now.kind == Kind::Card) radius = std::min(kSquircleCardRadius, (current.bottom - current.top) / 2);

    // The body: black, lighter while pressed; the media card turns to the cover's dark glass as it grows.
    D2D1_COLOR_F face = pressed && now.kind == Kind::Compact ? Rgb(colour::kIslandPressed) : Rgb(colour::kBlack);
    D2D1_COLOR_F glass = D2D1::ColorF(tone.r * .6f, tone.g * .6f, tone.b * .6f, .96f);
    if (now.kind == Kind::Card && now.source == Source::Media) {
        face = Blend(Rgb(colour::kBlack), glass, Smooth((contentAge - .12) / .2));
        // As on the phone, the screen shows through the card while it takes its colour.
        face.a -= .2f * std::sin(3.14159f * std::clamp(float(contentAge - .12) / .24f, 0.f, 1.f));
    }
    else if (before.kind == Kind::Card && before.source == Source::Media && contentAge < .12) face = Blend(glass, Rgb(colour::kBlack), Smooth(contentAge / .1));

    // The pill's old or new content, laid out in `box`.
    auto draw = [&](const Content& what, const D2D1_RECT_F& box, float opacity, const D2D1_RECT_F& within, float corner) {
        DrawSquircleContent(context, now, what, box, opacity, within, corner);
    };

    if (swapping) {
        return RenderWholeSquircle(context, now, leaving, radius, draw);
    }

    DrawCurrentSource(context, now, words, leaving, radius, face, draw);
}

std::array<D2D1_RECT_F, 2> Island::CompactWings(const D2D1_RECT_F& box) const {
    const float middle = (box.left + box.right) / 2;
    return {D2D1::RectF(box.left + 4, box.top + 2, middle - kCameraWidth / 2 - 4, box.bottom - 2),
            D2D1::RectF(middle + kCameraWidth / 2 + 4, box.top + 2, box.right - 4, box.bottom - 2)};
}

// Letters run into the black of the pill where the title goes on; an end that is all there stays whole.
void Island::FeatherWing(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float before, float after) {
    constexpr float kFeather = 12, kLetters = 8;  // no higher than the letters: the corners of the rim are beside them
    const float middle = (box.top + box.bottom) / 2;
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    const auto owner = device.As<IUnknown>();
    if (owner.Get() != compactDevice.Get()) {
        compactMask.Reset();
        compactDevice = owner;
    }
    auto& mask = compactMask;
    if (!mask) {
        const D2D1_GRADIENT_STOP colors[] = {{0, D2D1::ColorF(colour::kBlack, 1.f)}, {.55f, D2D1::ColorF(colour::kBlack, .35f)}, {1, D2D1::ColorF(colour::kBlack, 0.f)}};
        Com<ID2D1GradientStopCollection> stops;
        stops = gradient::Stops(context, colors, 3);
        if (stops) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(), D2D1::Point2F(1, 0)), stops.Get(), mask.Put());
    }
    if (!mask) return;
    auto fade = [&](float from, float to) {
        mask->SetStartPoint(D2D1::Point2F(from, 0));
        mask->SetEndPoint(D2D1::Point2F(to, 0));
        context->FillRectangle(D2D1::RectF(std::min(from, to), middle - kLetters, std::max(from, to), middle + kLetters), mask.Get());
    };
    if (before > .1f) fade(box.left, box.left + std::min(kFeather, before));
    if (after > .1f) fade(box.right, box.right - std::min(kFeather, after));
}

void Island::SquircleCompact(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    constexpr float kInset = 3;  // the tile from the rim
    const float high = box.bottom - box.top;
    const auto wings = CompactWings(box);
    if (content.source == Source::Media) {
        const auto art = D2D1::RectF(box.left + kInset, box.top + kInset, box.left + 45, box.bottom - kInset);
        if (auto shape = headline::Inner(art, kInset, high / 2)) {
            context->PushLayer(D2D1::LayerParameters1(art, shape.Get()), nullptr);
            Art(context, Cover(context), art, 0);
            context->PopLayer();
        }
        Scroll(context, pillTitle, media.title, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, wings[1], White(), true);
        FeatherWing(context, wings[1], pillTitle.Before(), pillTitle.After());
        return;
    }
    const activity::Item* item = Activity(content.source);
    if (!item) return;
    const D2D1_RECT_F tile = D2D1::RectF(box.left + kInset, box.top + kInset, box.left + high - kInset, box.bottom - kInset);
    const bool clock = item->kind == activity::Kind::Timer || item->kind == activity::Kind::Stopwatch;
    headline::Icon(context, *item, tile, kInset, high / 2, Rgb(clock ? colour::kClockViolet : item->notice ? item->accent : TileColour(item->kind)));
    draw::Label(context, activity::Text(*item), 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing,
                D2D1::RectF(tile.right + 6, box.top, box.right - 9, box.bottom), item->running ? White() : White(.6f), false);
}

void Island::SquircleCard(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    MediaCard::Hooks hooks;
    hooks.spot = [&](int id, const D2D1_RECT_F& rect) { spots.push_back({rect, id}); };
    hooks.press = [&](int id, const D2D1_RECT_F& rect, const std::function<void()>& body) {
        hooks.spot(id, rect);
        body();
    };
    const float height = CardHeight(Source::Media);
    headlinePlayer.SetPoster(height > 178 ? height - 178 : 0);
    // Its words are in and the shape has come to rest.
    if (!FrameClock::Instance().Running(this) && !DeckMotion()) hooks.over = &surface;
    headlinePlayer.Draw(context, box, 22, media, audio ? audio->DeviceName() : L"", surface.Scale(), hooks);
}

}  // namespace otb
