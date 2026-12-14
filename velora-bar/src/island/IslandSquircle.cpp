// The squircle island (SquircleIsland), copied from the owner's One UI phone videos: a black squircle pill with the cover
// or the activity's tile and its words at the right, slivers beside it for the activities before and after, a split
// into two blobs when it changes, and a card that drops below, turns to the cover's dark glass and fills in.
#include "island/Island.h"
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
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {

using namespace island;

namespace {

D2D1_COLOR_F Rgb(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }
D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(1, 1, 1, alpha); }

float Smooth(double t) {
    float k = float(std::clamp(t, 0.0, 1.0));
    return k * k * (3 - 2 * k);
}

D2D1_COLOR_F Blend(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float k) {
    return D2D1::ColorF(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, a.a + (b.a - a.a) * k);
}

// The phone's outlines are soft: a corner that reaches half the height is a plain round end, as the Dynamic Island's
// pill, and larger shapes turn on a gentle superellipse.
constexpr double kSoft = 2.6, kTile = 3.2;

Com<ID2D1Geometry> Outline(const D2D1_RECT_F& box, float radius) {
    float half = std::min(box.right - box.left, box.bottom - box.top) / 2;
    Com<ID2D1Geometry> shape;
    if (radius >= half - .5f) {
        Com<ID2D1RoundedRectangleGeometry> round;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(box, half, half), round.Put());
        if (round) round->QueryInterface(__uuidof(ID2D1Geometry), reinterpret_cast<void**>(shape.Put()));
    } else {
        auto path = Squircle(box, radius, kSoft);
        if (path) path->QueryInterface(__uuidof(ID2D1Geometry), reinterpret_cast<void**>(shape.Put()));
    }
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

void Disc(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillEllipse(D2D1::Ellipse(centre, radius, radius), brush.Get());
}

// The cover filling `box`, as a squircle.
void Art(ID2D1DeviceContext* context, ID2D1Bitmap* bitmap, const D2D1_RECT_F& box, float radius, float opacity = 1) {
    auto shape = Squircle(box, radius, kTile);
    if (!shape) return;
    if (!bitmap) {
        Tile(context, box, radius, Rgb(0x3A3F4A, opacity));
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

std::wstring Clock(double seconds) {
    int total = std::max(0, int(seconds + .5));
    wchar_t text[16];
    if (total >= 3600) swprintf(text, 16, L"%d:%02d:%02d", total / 3600, total / 60 % 60, total % 60);
    else swprintf(text, 16, L"%02d:%02d", total / 60, total % 60);
    return text;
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
    float left = (kHostWidth - width) / 2;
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

void Island::DrawCurrentSource(ID2D1DeviceContext*& context, auto& now, float& words, float& leaving, float& radius,
    D2D1_COLOR_F& face, auto& draw) {
    // The rim in the cover's colour and the slivers come after the words.
    float dress = now.kind == Kind::Compact ? Smooth((contentAge - .26) / .15) : 0;
    Fill(context, current, radius, face);
    if (auto edge = Outline(current, radius)) SoftEdge(context, edge.Get(), surface.Scale());
    if (dress > 0 && now.source == Source::Media && !pressed) {
        // An even line round the pill (the screen's top edge leaves a pixel above it).
        D2D1_RECT_F out = D2D1::RectF(current.left - .5f, current.top - .5f, current.right + .5f, current.bottom + .5f);
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(D2D1::ColorF(rim.r * .72f, rim.g * .72f, rim.b * .72f, dress), line.Put());
        auto shape = Outline(out, radius + .5f);
        if (line && shape) context->DrawGeometry(shape.Get(), line.Get(), 1.2f);
    }
    if (dress > 0) {
        for (int side : {-1, 1}) {
            D2D1_RECT_F box;
            if (!Sliver(side, box)) continue;
            Com<ID2D1SolidColorBrush> ink;
            context->CreateSolidColorBrush(D2D1::ColorF(.24f, .27f, .33f, .92f * dress), ink.Put());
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
    Fill(context, old, radius, Rgb(0x000000));
    Fill(context, fresh, radius, Rgb(0x000000));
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
    D2D1_COLOR_F face = pressed && now.kind == Kind::Compact ? Rgb(0x1A1A1A) : Rgb(0x000000);
    D2D1_COLOR_F glass = D2D1::ColorF(tone.r * .6f, tone.g * .6f, tone.b * .6f, .96f);
    if (now.kind == Kind::Card && now.source == Source::Media) {
        face = Blend(Rgb(0x000000), glass, Smooth((contentAge - .12) / .2));
        // As on the phone, the screen shows through the card while it takes its colour.
        face.a -= .2f * std::sin(3.14159f * std::clamp(float(contentAge - .12) / .24f, 0.f, 1.f));
    }
    else if (before.kind == Kind::Card && before.source == Source::Media && contentAge < .12) face = Blend(glass, Rgb(0x000000), Smooth(contentAge / .1));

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

void Island::CompactWing(ID2D1DeviceContext* context, const D2D1_RECT_F& box, const std::function<void()>& body) {
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    const auto owner = device.As<IUnknown>();
    if (owner.Get() != compactDevice.Get()) {
        compactMask.Reset();
        compactDevice = owner;
    }
    auto& mask = compactMask;
    if (!mask) {
        // Feather moving letters into the empty camera space; the square cover keeps its own complete silhouette.
        const D2D1_GRADIENT_STOP colors[] = {{0, White(0)}, {.12f, White(.65f)}, {.22f, White()}, {.84f, White()}, {1, White(0)}};
        Com<ID2D1GradientStopCollection> stops;
        context->CreateGradientStopCollection(colors, 5, stops.Put());
        if (stops) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(box.left, 0), D2D1::Point2F(box.right, 0)), stops.Get(), mask.Put());
    }
    if (mask) {
        mask->SetStartPoint(D2D1::Point2F(box.left, 0));
        mask->SetEndPoint(D2D1::Point2F(box.right, 0));
    }
    context->PushLayer(D2D1::LayerParameters1(box, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), 1, mask.Get()), nullptr);
    body();
    context->PopLayer();
}

void Island::SquircleCompact(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    const float middle = (box.top + box.bottom) / 2, high = box.bottom - box.top;
    const auto wings = CompactWings(box);
    if (content.source == Source::Media) {
        Art(context, Cover(context), D2D1::RectF(box.left + 2, box.top + 2, box.left + 42, box.bottom - 2), (high - 4) / 2);
        CompactWing(context, wings[1], [&] {
            Scroll(context, pillTitle, media.title, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, wings[1], White(), true);
        });
        return;
    }
    const activity::Item* item = Activity(content.source);
    if (!item) return;
    const float iconMiddle = (wings[0].left + wings[0].right) / 2;
    D2D1_RECT_F tile = D2D1::RectF(iconMiddle - (high - 4) / 2, middle - (high - 4) / 2, iconMiddle + (high - 4) / 2, middle + (high - 4) / 2);
    if (!item->notice) Tile(context, tile, 9, Rgb(item->kind == activity::Kind::Timer ? 0x625DE0 : TileColour(item->kind)));
    live_view::Icon(context, *item, tile);
    draw::Label(context, activity::Text(*item), 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, wings[1],
                item->running ? White() : White(.6f), false);
}

void Island::DrawOutputCard(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, float& x, float& width, float& y,
    float& height) {
    // The cover blown up behind, dark towards the edges.
    if (media.cover) {
        D2D1_RECT_F picture = D2D1::RectF(x + width * .16f, y, box.right - width * .16f, box.bottom);
        Art(context, Cover(context), picture, 0, .5f);
        D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(tone.r * .6f, tone.g * .6f, tone.b * .6f, 1)},
                                      {.5f, D2D1::ColorF(tone.r * .6f, tone.g * .6f, tone.b * .6f, 0)},
                                      {1.f, D2D1::ColorF(tone.r * .6f, tone.g * .6f, tone.b * .6f, 1)}};
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1LinearGradientBrush> sides;
        context->CreateGradientStopCollection(stops, 3, collection.Put());
        if (collection)
            context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(picture.left, 0), D2D1::Point2F(picture.right, 0)), collection.Get(),
                                               sides.Put());
        if (sides) context->FillRectangle(D2D1::RectF(picture.left - 1, y, picture.right + 1, box.bottom), sides.Get());
        Com<ID2D1SolidColorBrush> shade;
        context->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, .28f), shade.Put());
        if (shade) context->FillRectangle(D2D1::RectF(x, y + height * .55f, box.right, box.bottom), shade.Get());
    }
    std::wstring device = audio ? audio->DeviceName() : L"";
    draw::Label(context, device, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x + 27, y + 14, x + width - 70, y + 30), White(.92f), false);
    glyphs::Draw(context, "audio-output", White(), D2D1::Point2F(x + 321, y + 22), 18);
    spots.push_back(Spot{D2D1::RectF(x + 303, y + 6, x + 341, y + 40), kOutput});
    std::wstring line = L"♪  " + media.title + (media.artist.empty() ? L"" : L"  •  " + media.artist);
    Scroll(context, lineTitle, line, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(x + 24, y + 36, box.right - 24, y + 54), White(), true);
    spots.push_back(Spot{D2D1::RectF(x, y, box.right - 60, y + 54), kHead});
    if (MediaCard::CanOpen(media)) {
        spots.push_back(Spot{D2D1::RectF(x + width * .16f, y, box.right - width * .16f, box.bottom), kCover});
    }
}

void Island::DrawMediaTransport(ID2D1DeviceContext*& context, float& y, float& x, D2D1_COLOR_F& ink) {
    // Shuffle, previous, play or pause, next, repeat.
    float row = y + 116;
    for (float centre : {118.f, 178.f, 238.f}) Disc(context, D2D1::Point2F(x + centre, row), 21, White(.1f));
    auto key = [&](int id, const char* kind, float centre, float size, float alpha) {
        glyphs::Draw(context, kind, White(alpha), D2D1::Point2F(x + centre, row), size);
        spots.push_back(Spot{D2D1::RectF(x + centre - 21, row - 21, x + centre + 21, row + 21), id});
    };
    key(kShuffle, "shuffle", 68, 17, media.canShuffle ? (media.shuffling ? 1.f : .75f) : .35f);
    key(kBack, "previous", 118, 15, media.canPrevious ? 1.f : .4f);
    key(kPlay, media.playing ? "pause" : "play", 178, 16, 1);
    key(kForward, "next", 238, 15, media.canNext ? 1.f : .4f);
    if (media.shuffling) Disc(context, D2D1::Point2F(x + 68, row + 14), 1.8f, ink);
    // Repeat: two arrows round, "A" for the list and "1" for the track.
    float cx = x + 289;
    Com<ID2D1SolidColorBrush> stroke;
    context->CreateSolidColorBrush(White(media.canRepeat ? (media.repeat ? 1.f : .75f) : .35f), stroke.Put());
    if (stroke) {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 9, row - 6.5f, cx + 9, row + 6.5f), 5, 5), stroke.Get(), 1.6f);
        draw::Label(context, media.repeat == 1 ? L"1" : L"A", 7.5f, DWRITE_FONT_WEIGHT_BOLD, Align::Center, D2D1::RectF(cx - 7, row - 6, cx + 7, row + 6),
                    stroke->GetColor(), false);
    }
    if (media.repeat) Disc(context, D2D1::Point2F(cx, row + 14), 1.8f, ink);
    spots.push_back(Spot{D2D1::RectF(cx - 21, row - 21, cx + 21, row + 21), kRepeat});
}

bool Island::DrawSquircleLayer(ID2D1DeviceContext*& context, float& left, float& base, float& knob, D2D1_COLOR_F& ink,
    double& time, int& layer) {
    Com<ID2D1SolidColorBrush> brush;
    D2D1_COLOR_F colour = layer == 2 ? Blend(ink, White(), .55f) : ink;
    colour.a = layer == 0 ? .4f : layer == 1 ? .65f : .55f;
    context->CreateSolidColorBrush(colour, brush.Put());
    Com<ID2D1PathGeometry> wave;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(wave.Put());
    Com<ID2D1GeometrySink> sink;
    if (!brush || !wave || FAILED(wave->Open(sink.Put()))) return true;
    sink->BeginFigure(D2D1::Point2F(left, base), D2D1_FIGURE_BEGIN_FILLED);
    for (float p = left; p <= knob; p += 3) {
        float along = (p - left) / (knob - left), envelope = std::sin(3.14159f * std::clamp(along, 0.f, 1.f));
        float swell = float(std::sin(p / (13.0 + layer * 5) + time * (2.2 + layer * .8) + layer * 2.1) * .5 + .5);
        sink->AddLine(D2D1::Point2F(p, base - 1 - envelope * swell * (9.5f - layer * 2)));
    }
    sink->AddLine(D2D1::Point2F(knob, base));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    context->FillGeometry(wave.Get(), brush.Get());
    return false;
}

void Island::SquircleCard(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    float x = box.left, y = box.top, w = box.right - box.left, h = box.bottom - box.top;
    DrawOutputCard(context, box, x, w, y, h);

    // The progress with its waves and the ringed knob.
    double at = media.Current(), length = media.duration;
    float done = length > 0 ? float(std::clamp(at / length, 0.0, 1.0)) : 0;
    float left = x + 25, right = x + w - 24, base = y + 72, knob = left + (right - left) * done;
    Fill(context, D2D1::RectF(left, base - 2.5f, right, base + 2.5f), 2.5f, White(.22f));
    D2D1_COLOR_F ink = accent;
    double time = media.playing && style::Animations() ? double(GetTickCount64() % 1000000) / 1000 : 0;
    if (knob - left > 12)
        for (int layer = 0; layer < 3; ++layer) {
            if (DrawSquircleLayer(context, left, base, knob, ink, time, layer)) continue;
        }
    Fill(context, D2D1::RectF(left, base - 2.5f, std::max(left + 5, knob), base + 2.5f), 2.5f, ink);
    Disc(context, D2D1::Point2F(knob, base), 9, White());
    Disc(context, D2D1::Point2F(knob, base), 6.5f, ink);
    spots.push_back(Spot{D2D1::RectF(left, base - 11, right, base + 11), kSeek});
    draw::Label(context, Clock(at), 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 2, y + 81, left + 60, y + 96), White(.55f), false);
    draw::Label(context, length > 0 ? Clock(length) : L"", 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(right - 60, y + 81, right + 2, y + 96),
                White(.55f), false);

    DrawMediaTransport(context, y, x, ink);
}

}  // namespace otb
