// The island's pictures, measured from the owner's MacBook island videos (points taken as DIPs).
#include "island/Island.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "ui/MediaCard.h"
#include "ui/LiveActivityView.h"

#include <algorithm>
#include <cmath>

#include "gfx/FrameClock.h"
#include "island/IslandParts.h"
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/BudsSymbol.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {

using namespace island;

namespace {

D2D1_COLOR_F Rgb(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }
D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(colour::kWhite, alpha); }

void Round(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Disc(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillEllipse(D2D1::Ellipse(centre, radius, radius), brush.Get());
}

void Sign(ID2D1DeviceContext* context, const wchar_t* sign, float size, const D2D1_RECT_F& box, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) Text::Draw(context, sign, Text::Symbols(size), box, brush.Get());
}

// The cover filling `box` (cut at its sides when it is not that shape), rounded.
void Art(ID2D1DeviceContext* context, ID2D1Bitmap* bitmap, const D2D1_RECT_F& box, float radius) {
    if (!bitmap) {
        Round(context, box, radius, Rgb(colour::kCoverPlaceholder));
        return;
    }
    auto size = bitmap->GetSize();
    Com<ID2D1BitmapBrush> brush;
    if (FAILED(context->CreateBitmapBrush(bitmap, brush.Put()))) return;
    float w = box.right - box.left, h = box.bottom - box.top, scale = std::max(w / size.width, h / size.height);
    brush->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                        D2D1::Matrix3x2F::Translation(box.left + (w - size.width * scale) / 2, box.top + (h - size.height * scale) / 2));
    brush->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

std::wstring Clock(double seconds) {
    int total = std::max(0, int(seconds + .5));
    wchar_t text[16];
    if (total >= 3600) swprintf(text, 16, L"%d:%02d:%02d", total / 3600, total / 60 % 60, total % 60);
    else swprintf(text, 16, L"%d:%02d", total / 60, total % 60);
    return text;
}

const D2D1_COLOR_F kOrange = D2D1::ColorF(colour::kOrange), kRed = D2D1::ColorF(colour::kDeepRed);

}  // namespace

void Island::DrawBars(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float high, D2D1_COLOR_F color) {
    // The little waveform: five round bars, dots while paused.
    bool moving = media.playing && style::Animations();
    double now = FrameClock::Milliseconds();
    const float shape[] = {.45f, .75f, 1.f, .65f, .35f};
    float x = centre.x - 8.5f;
    for (int i = 0; i < 5; ++i) {
        float tall = 2;
        if (moving) {
            double beat = std::sin(now / (95 + i * 17) + i * 1.9) * .5 + .5;
            tall = std::max(2.f, high * shape[i] * float(.35 + .65 * beat));
        }
        Round(context, D2D1::RectF(x + i * 3.8f, centre.y - tall / 2, x + i * 3.8f + 2, centre.y + tall / 2), 1, color);
    }
}

void Island::DrawCompact(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    float middle = (box.top + box.bottom) / 2;
    if (content.source == Source::Media) {
        Art(context, Cover(context), D2D1::RectF(box.left + 11, middle - 7, box.left + 31, middle + 7), 3.5f);
        DrawBars(context, D2D1::Point2F(box.right - 22, middle), 12, White(.9f));
        return;
    }
    const activity::Item* item = Activity(content.source);
    if (!item) return;
    if (item->notice || activity::Live(item->kind)) {
        live_view::Icon(context, *item, D2D1::RectF(box.left + 7, box.top + 4, box.left + 23, box.bottom - 4));
        draw::Label(context, activity::Text(*item), 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing,
                    D2D1::RectF(box.left + 30, box.top, box.right - 10, box.bottom), live_view::Ink(*item), false);
        return;
    }
    D2D1_COLOR_F ink = content.source == Source::Recording ? kRed : kOrange;
    glyphs::Draw(context, activity::Glyph(item->kind), ink, D2D1::Point2F(box.left + 19, middle), 13);
    if (!item->running) ink.a = .6f;
    draw::Label(context, activity::Text(*item), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing,
                D2D1::RectF(box.left + 30, box.top, box.right - 12, box.bottom), ink, false);
}

void Island::DrawSatellite(ID2D1DeviceContext* context, const D2D1_RECT_F& box, Source source, float alpha) {
    if (alpha <= 0) return;
    float half = (box.right - box.left) / 2;
    D2D1_POINT_2F centre = D2D1::Point2F(box.left + half, box.top + half);
    if (source == Source::Media) {
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), alpha), nullptr);
        Art(context, Cover(context), D2D1::RectF(centre.x - half * .62f, centre.y - half * .62f, centre.x + half * .62f, centre.y + half * .62f), half * .62f);
        context->PopLayer();
        return;
    }
    const activity::Item* item = Activity(source);
    if (!item) return;
    if (item->notice || activity::Live(item->kind)) {
        live_view::Icon(context, *item, D2D1::RectF(box.left + 4, box.top + 4, box.right - 4, box.bottom - 4));
        return;
    }
    D2D1_COLOR_F ink = source == Source::Recording ? kRed : kOrange;
    ink.a = alpha;
    glyphs::Draw(context, activity::Glyph(item->kind), ink, centre, half * 1.1f);
}

void Island::BlendLevelColors(ID2D1DeviceContext*& context, float& radius, auto& outline, D2D1_RECT_F& filled,
    auto& inside) {
    float run = float(std::fmod(FrameClock::Milliseconds() / 1600.0, 1.0));
    float blend = (std::sin(run * 6.2831853f) + 1) / 2;
    auto mix = [blend](UINT a, UINT b) {
        D2D1_COLOR_F x = Rgb(a), y = Rgb(b);
        return D2D1::ColorF(x.r + (y.r - x.r) * blend, x.g + (y.g - x.g) * blend, x.b + (y.b - x.b) * blend);
    };
    D2D1_GRADIENT_STOP stops[] = {{0.f, mix(colour::kLightDeep, colour::kLightSky)}, {.5f, mix(colour::kLightCyan, colour::kLightBlue)}, {1.f, mix(colour::kLightBlue, colour::kLightIce)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> blue;
    collection = gradient::Stops(context, stops, 3);
    if (collection)
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(filled.left, 0), D2D1::Point2F(filled.right, 0)),
                                           collection.Get(), blue.Put());
    if (blue) inside(outline.Get(), [&] { context->FillRoundedRectangle(D2D1::RoundedRect(filled, radius, radius), blue.Get()); });
}

void Island::DrawLevelTrack(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, D2D1_RECT_F& track, float& height,
    float& radius, float& middle, bool& charge, auto& outline, float& fill) {
    // Below one round end the same shape slides out to the left, so the bar keeps shrinking down to nothing.
    D2D1_RECT_F filled = D2D1::RectF(track.left + std::min(0.f, fill - height), track.top, track.left + fill, track.bottom);
    auto inside = [&](ID2D1Geometry* clip, const std::function<void()>& body) {
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip), nullptr);
        body();
        context->PopLayer();
    };
    Com<ID2D1RoundedRectangleGeometry> level;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(filled, radius, radius), level.Put());
    if (charge) {
        // Blue, with the light of the charging animation running along it.
        if (fill > 0) {
            BlendLevelColors(context, radius, outline, filled, inside);
        }
        std::wstring label = content.value >= 0 ? std::to_wstring(content.value) + L"%" : L"–";
        float centre = (box.left + box.right) / 2;
        glyphs::Draw(context, "bolt", White(), D2D1::Point2F(centre - 25, middle), 15);
        draw::Label(context, label, 15, DWRITE_FONT_WEIGHT_BOLD, Align::Center, D2D1::RectF(centre - 22, track.top, centre + 34, track.bottom), White(), false);
        return;
    }
    if (fill > 0) inside(outline.Get(), [&] { Round(context, filled, radius, White(.96f)); });
    const char* glyph = content.light ? "brightness" : content.muted || content.value == 0 ? "mute" : content.value <= 33 ? "volume-low" : "volume";
    D2D1_POINT_2F mark = D2D1::Point2F(track.left + height / 2 + 2, middle);
    std::wstring number = style::ValueNumbers() ? std::to_wstring(content.muted ? 0 : std::max(0, content.value)) : std::wstring();
    D2D1_RECT_F place = D2D1::RectF(track.right - 44, track.top, track.right - 12, track.bottom);
    // Light on the dark track, dark where the white fill covers it.
    auto words = [&](D2D1_COLOR_F ink) {
        if (content.light || !DrawOutputBuds(context, deckDevice, ink, mark, height * .5f + 1, content.muted || content.value == 0)) {
            glyphs::Draw(context, glyph, ink, mark, height * .5f + 1);
        }
        if (!number.empty()) draw::Label(context, number, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing, place, ink, false);
    };
    words(White());
    if (fill > 0) inside(level.Get(), [&] { words(Rgb(colour::kLevelInk)); });
}

void Island::DrawLevel(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    // The keyboard bar's slider inside the island: the whole pill is the bar, filled to the level.
    D2D1_RECT_F track = D2D1::RectF(box.left + kLevelInset, box.top + kLevelInset, box.right - kLevelInset, box.bottom - kLevelInset);
    float height = track.bottom - track.top, width = track.right - track.left, radius = height / 2, middle = (track.top + track.bottom) / 2;
    bool charge = content.kind == Kind::Charge;
    Round(context, track, radius, White(.16f));
    Com<ID2D1RoundedRectangleGeometry> outline;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(track, radius, radius), outline.Put());
    float fill = width * std::clamp(levelShown, 0.f, 100.f) / 100.f;
    return DrawLevelTrack(context, box, track, height, radius, middle, charge, outline, fill);
}

void Island::DrawMediaTip(ID2D1DeviceContext*& context, float& row, float& centre, bool& forward) {
    D2D1_POINT_2F middle = D2D1::Point2F(centre, row);
    const float r = 9.5f;
    Com<ID2D1SolidColorBrush> ink;
    context->CreateSolidColorBrush(White(), ink.Put());
    Com<ID2D1PathGeometry> arc;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(arc.Put());
    Com<ID2D1GeometrySink> sink;
    if (!ink || !arc || FAILED(arc->Open(sink.Put()))) return;
    // A circle open at the top, the arrowhead pointing the way the time goes.
    float way = forward ? 1.f : -1.f;
    sink->BeginFigure(D2D1::Point2F(centre, row - r), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(centre + way * r * .82f, row - r * .57f), D2D1::SizeF(r, r), 0,
                                  forward ? D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE : D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    context->DrawGeometry(arc.Get(), ink.Get(), 1.7f);
    Com<ID2D1PathGeometry> head;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(head.Put());
    Com<ID2D1GeometrySink> tip;
    if (head && SUCCEEDED(head->Open(tip.Put()))) {
        tip->BeginFigure(D2D1::Point2F(centre + way * 4.5f, row - r), D2D1_FIGURE_BEGIN_FILLED);
        tip->AddLine(D2D1::Point2F(centre - way * 1.5f, row - r - 4));
        tip->AddLine(D2D1::Point2F(centre - way * 1.5f, row - r + 4));
        tip->EndFigure(D2D1_FIGURE_END_CLOSED);
        tip->Close();
        context->FillGeometry(head.Get(), ink.Get());
    }
    draw::Label(context, L"10", 8.5f, DWRITE_FONT_WEIGHT_BOLD, Align::Center, D2D1::RectF(middle.x - 9, middle.y - 5, middle.x + 9, middle.y + 7), White(), false);
}

void Island::DrawMediaControls(ID2D1DeviceContext*& context, float& y, float& x) {
    // Back, play or pause, forward: ten seconds in a browser or video app, the track elsewhere.
    float row = y + 103;
    auto ten = [&](float centre, bool forward) {
        DrawMediaTip(context, row, centre, forward);
    };
    bool tracks = SkipsTrack() || !media.canSeek;
    if (tracks) {
        glyphs::Draw(context, "previous", White(), D2D1::Point2F(x + 58, row), 20);
        glyphs::Draw(context, "next", White(), D2D1::Point2F(x + 182, row), 20);
    } else {
        ten(x + 58, false);
        ten(x + 182, true);
    }
    if (media.playing) {
        Round(context, D2D1::RectF(x + 113, row - 11, x + 118.5f, row + 11), 1.5f, White());
        Round(context, D2D1::RectF(x + 122.5f, row - 11, x + 128, row + 11), 1.5f, White());
    } else {
        glyphs::Draw(context, "play", White(), D2D1::Point2F(x + 121, row), 22);
    }
    spots.push_back(Spot{D2D1::RectF(x + 38, row - 18, x + 78, row + 18), kBack});
    spots.push_back(Spot{D2D1::RectF(x + 100, row - 18, x + 140, row + 18), kPlay});
    spots.push_back(Spot{D2D1::RectF(x + 162, row - 18, x + 202, row + 18), kForward});
}

void Island::DrawMediaCard(ID2D1DeviceContext* context, const D2D1_RECT_F& shape) {
    float x = shape.left, y = shape.top, scale = (shape.right - shape.left) / (kCardWidth / kCardDesign);
    D2D1_RECT_F box = D2D1::RectF(x, y, x + (shape.right - shape.left) / scale, y + (shape.bottom - shape.top) / scale);
    D2D1_MATRIX_3X2_F kept;
    context->GetTransform(&kept);
    context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, D2D1::Point2F(x, y)) * kept);
    size_t first = spots.size();
    Art(context, Cover(context), D2D1::RectF(x + 13, y + 22, x + 55, y + 50), 5);
    Scroll(context, cardTitle, media.title, 12, DWRITE_FONT_WEIGHT_BOLD, D2D1::RectF(x + 63, y + 22, x + 196, y + 38), White(), false);
    Scroll(context, cardArtist, media.artist, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, D2D1::RectF(x + 63, y + 38, x + 196, y + 54), White(.55f), false);
    DrawBars(context, D2D1::Point2F(x + 215, y + 34), 14, White(.85f));
    spots.push_back(Spot{D2D1::RectF(x, y, box.right, y + 60), kHead});
    if (MediaCard::CanOpen(media)) {
        spots.push_back(Spot{D2D1::RectF(x + 8, y + 12, x + 60, y + 58), kCover});
    }
    // Elapsed, the thick bar, what is left.
    double at = media.Current(), length = media.duration;
    draw::Label(context, Clock(at), 10, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x + 13, y + 64, x + 42, y + 80), White(.5f), false);
    draw::Label(context, length > 0 ? L"−" + Clock(length - at) : L"", 10, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing,
                D2D1::RectF(x + 195, y + 64, box.right - 13, y + 80), White(.5f), false);
    D2D1_RECT_F track = D2D1::RectF(x + 43, y + 68.5f, x + 192, y + 75.5f);
    Round(context, track, 3.5f, White(.18f));
    if (length > 0) {
        float done = float(std::clamp(at / length, 0.0, 1.0));
        Com<ID2D1RoundedRectangleGeometry> shape;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(track, 3.5f, 3.5f), shape.Put());
        context->PushLayer(D2D1::LayerParameters1(track, shape.Get()), nullptr);
        Round(context, D2D1::RectF(track.left, track.top, track.left + std::max(3.f, (track.right - track.left) * done), track.bottom), 0, White(.75f));
        context->PopLayer();
    }
    spots.push_back(Spot{D2D1::RectF(track.left, track.top - 7, track.right, track.bottom + 7), kSeek});
    DrawMediaControls(context, y, x);
    context->SetTransform(kept);
    Enlarge(first, D2D1::Point2F(x, y), scale);
}

void Island::DrawActivityShape(ID2D1DeviceContext*& context, const D2D1_RECT_F& shape, auto& item) {
    if (item->notice) {
        Round(context, shape, 24, live_view::Background(*item));
        live_view::ExternalCard(context, *item, shape, 1, [&](const auto& target, bool open) { spots.push_back({target, open ? kOpen : kClose}); });
        return;
    }
    if (item->kind == activity::Kind::Timer || item->kind == activity::Kind::Stopwatch) {
        live_view::ClockCard(context, *item, shape, 1, [&](const auto& target, activity::Control action) {
            spots.push_back({target, action == activity::Control::Toggle ? kClockToggle : action == activity::Control::Reset ? kClockReset : kClockLap});
        });
        return;
    }
    float scale = (shape.bottom - shape.top) / (kActivityCardHeight / kCardDesign);
    D2D1_RECT_F box = D2D1::RectF(shape.left, shape.top, shape.left + (shape.right - shape.left) / scale, shape.top + (shape.bottom - shape.top) / scale);
    D2D1_MATRIX_3X2_F kept;
    context->GetTransform(&kept);
    context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, D2D1::Point2F(shape.left, shape.top)) * kept);
    size_t first = spots.size();
    float middle = (box.top + box.bottom) / 2, x = box.left + 14;
    auto key = [&](int id, const wchar_t* sign, D2D1_COLOR_F face, D2D1_COLOR_F ink) {
        Disc(context, D2D1::Point2F(x + 18, middle), 18, face);
        Sign(context, sign, 14, D2D1::RectF(x, middle - 18, x + 36, middle + 18), ink);
        spots.push_back(Spot{D2D1::RectF(x, middle - 18, x + 36, middle + 18), id});
        x += 42;
    };
    if (content.source == Source::Recording) {
        key(kStop, L"\xE71A", kRed, White());
        draw::Label(context, loc::T(L"화면 녹화"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x + 4, box.top, x + 90, box.bottom), White(), false);
    } else {
        key(kOpen, L"\xE8A7", Rgb(colour::kOrange, .28f), kOrange);
        key(kClose, L"\xE711", White(.16f), White());
    }
    draw::Label(context, activity::Text(*item, content.source == Source::Stopwatch), 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing,
                D2D1::RectF(x - 2, box.top, box.right - 18, box.bottom), content.source == Source::Recording ? kRed : kOrange, false);
    context->SetTransform(kept);
    Enlarge(first, D2D1::Point2F(shape.left, shape.top), scale);
}

void Island::DrawActivityCard(ID2D1DeviceContext* context, const D2D1_RECT_F& shape) {
    const activity::Item* item = Activity(content.source);
    if (!item) return;
    if (activity::Live(item->kind)) {
        Round(context, shape, 24, live_view::Background(*item));
        live_view::SourceCard(context, *item, shape, [this](const auto& rect, live_view::Action action) {
            spots.push_back({rect, kLiveAction + int(action)});
        });
        return;
    }
    return DrawActivityShape(context, shape, item);
}

void Island::DrawNotice(ID2D1DeviceContext* context, const D2D1_RECT_F& card) {
    // IslandNotificationView: a 28 row with the fold chevron, then (16 in, 12 up and down) the app's logo (36) beside
    // the app (11), the title (14 semibold) and up to two lines of text (12).
    D2D1_POINT_2F chevron = D2D1::Point2F(card.right - 26, card.top + 14);
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Rotation(-90, chevron) * before);
    glyphs::Draw(context, "chevron", White(), chevron, 14);
    context->SetTransform(before);
    float left = card.left + 16, middle = card.top + 28 + (card.bottom - card.top - 28) / 2;
    ID2D1Bitmap* logo = nullptr;
    Com<ID2D1Bitmap> made;
    if (notice.Face()) {
        context->CreateBitmapFromWicBitmap(notice.Face().Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(made.Put()));
        logo = made.Get();
    } else if (!notice.appId.empty()) {
        logo = Icons::Get(context, L"shell:AppsFolder\\" + notice.appId, int(36 * surface.Scale() + .5f));
    }
    if (logo) context->DrawBitmap(logo, D2D1::RectF(left, middle - 16, left + 36, middle + 20), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    float x = left + 48, right = card.right - 16, top = middle - 38;
    draw::Label(context, notice.app, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, top, right, top + 16), White(.8f), false);
    draw::Label(context, notice.title, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x, top + 19, right, top + 39), White(), false);
    draw::Label(context, notice.body, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, top + 42, right, top + 78), White(.9f), true, true);
}

}  // namespace otb
