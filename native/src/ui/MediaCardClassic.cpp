// MediaCard::DrawClassic: the player UI 8.5 shows (MediaPlayerView with Modern off, condensed).
#include <algorithm>
#include <cmath>

#include "ui/BudsSymbol.h"
#include "gfx/Colours.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/MediaCard.h"

namespace otb {

using draw::Label;

namespace {


// NowBar.Clock: m:ss, h:mm:ss from an hour.
std::wstring Time(double seconds) {
    int total = int(std::max(0.0, seconds));
    wchar_t text[32];
    if (total >= 3600) swprintf(text, ARRAYSIZE(text), L"%d:%02d:%02d", total / 3600, total / 60 % 60, total % 60);
    else swprintf(text, ARRAYSIZE(text), L"%d:%02d", total / 60, total % 60);
    return text;
}

}  // namespace

void MediaCard::DrawClassicRoute(ID2D1DeviceContext*& context, auto& media, auto& hooks, float& left, float& right,
    auto& brush, D2D1_COLOR_F& ink, D2D1_COLOR_F& muted, float& y) {
    // The cover (32, radius 9) with the title and artist (36, 2 below).
    D2D1_RECT_F art = D2D1::RectF(left + 4, y + 4, left + 36, y + 36);
    if (coverBitmap) {
        draw::Cover(context, coverBitmap.Get(), art, 9);
    } else {
        context->FillRoundedRectangle(D2D1::RoundedRect(art, 9, 9), brush.Get());
        glyphs::Draw(context, "volume", ink, D2D1::Point2F(art.left + 16, art.top + 16), 18);
    }
    Label(context, media.title, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 42, y + 2, right - 33, y + 21), ink, false);
    Label(context, media.artist, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 42, y + 21, right - 33, y + 36), muted, false);
    y += 36;
    // The timeline (34): the slim bar (6 thick, a 4.5 thumb), the times below.
    float barLeft = left + 2, barRight = right - 2, mid = y + 11;
    double value = SeekValue(media);
    bool canSeek = media.canSeek && media.duration > 0;
    D2D1_RECT_F track = D2D1::RectF(barLeft, mid - 3, barRight, mid + 3);
    brush->SetColor(D2D1::ColorF(colour::kBlack, 0x26 / 255.f));
    context->FillRoundedRectangle(D2D1::RoundedRect(track, 3, 3), brush.Get());
    brush->SetColor(D2D1::ColorF(colour::kSliderTrack, 0x28 / 255.f));
    context->DrawRoundedRectangle(D2D1::RoundedRect(track, 3, 3), brush.Get(), .7f);
    float filled = (barRight - barLeft) * float(std::clamp(value, 0.0, 1.0));
    brush->SetColor(D2D1::ColorF(colour::kControlWhite));
    if (filled > 0) context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(barLeft, mid - 3, barLeft + filled, mid + 3), std::min(3.f, filled / 2), 3), brush.Get());
    if (canSeek) {
        float thumb = barLeft + 5 + (barRight - barLeft - 10) * float(std::clamp(value, 0.0, 1.0));
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumb, mid), 4.5f, 4.5f), brush.Get());
    }
    // Down / Move map over the span 12 in from both ends of seekRect (the wave's); this bar uses its whole width.
    seekRect = D2D1::RectF(barLeft - 12, y + 2, barRight + 12, y + 20);
    hooks.spot(ids.seek, D2D1::RectF(barLeft, y + 2, barRight, y + 20));
    Label(context, media.duration > 0 ? Time(value * media.duration) : L"실시간", 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(barLeft, y + 19, barRight, y + 33), muted, false);
    if (media.duration > 0) {
        std::wstring total = Time(media.duration);
        float w = draw::TextWidth(total, 10, DWRITE_FONT_WEIGHT_NORMAL);
        Label(context, total, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(barRight - w, y + 19, barRight + 4, y + 33), muted, false);
    }
}

void MediaCard::DrawClassicControl(ID2D1DeviceContext*& context, auto& media, auto& hooks, auto& brush, D2D1_COLOR_F& ink,
    float& centerY, int& id, float& x, const char*& glyph, bool& circle) {
    D2D1_RECT_F box = D2D1::RectF(x - 18, centerY - 18, x + 18, centerY + 18);
    hooks.press(id, box, [&] {
        bool enabled = Enabled(id, media);
        if (circle) {
            brush->SetColor(D2D1::ColorF(colour::kControlWhite, (enabled ? 255 : 102) / 255.f));
            context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, centerY), 18, 18), brush.Get());
        }
        D2D1_COLOR_F colour = circle ? D2D1::ColorF(colour::kDarkInk) : ink;
        if (!enabled) colour.a = .4f;
        glyphs::Draw(context, glyph, colour, D2D1::Point2F(x, centerY), 20);
    });
}

void MediaCard::DrawClassic(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, const MediaSession::State& media, const std::wstring& deviceName, const Hooks& hooks) {
    float left = rect.left + 14, right = rect.right - 14;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, 0x18 / 255.f), brush.Put());
    D2D1_COLOR_F ink = D2D1::ColorF(colour::kWhite), muted = media.active ? D2D1::ColorF(colour::kClassicArtist) : D2D1::ColorF(colour::kClassicMuted);
    std::string device = deviceName.find(L"Buds") != std::wstring::npos || deviceName.find(L"헤드") != std::wstring::npos || deviceName.find(L"이어") != std::wstring::npos
                             ? "headphones"
                             : "volume";
    auto outputKey = [&](float cx, float cy) {
        D2D1_RECT_F key = D2D1::RectF(cx - 14, cy - 14, cx + 14, cy + 14);
        hooks.press(ids.output, key, [&] { glyphs::Draw(context, "audio-output", ink, D2D1::Point2F(cx, cy), 19); });
    };
    if (!media.active) {
        // The idle row: QuickPanel.Card with round ends, a speaker, the words and the output key.
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, (rect.bottom - rect.top) / 2, (rect.bottom - rect.top) / 2), brush.Get());
        float cy = (rect.top + rect.bottom) / 2;
        glyphs::Draw(context, "volume", ink, D2D1::Point2F(left + 14, cy), 23);
        Label(context, L"재생 중인 미디어 없음", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 40, rect.top, right - 28, rect.bottom), ink, false);
        outputKey(right - 14, cy);
        return;
    }
    context->FillRoundedRectangle(D2D1::RoundedRect(rect, 28, 28), brush.Get());
    DrawSurface(context, rect, 28, media, 1);
    float y = rect.top + 12;
    // The route (20): the device, its name and the output key in a 36 column.
    if (!DrawOutputBuds(context, deviceName, ink, D2D1::Point2F(left + 7, y + 10), 18)) glyphs::Draw(context, device, ink, D2D1::Point2F(left + 7, y + 10), 14);
    Label(context, deviceName.empty() ? L"오디오 출력" : deviceName, 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left + 22, y, right - 36, y + 20), ink, false);
    outputKey(right - 18, y + 10);
    y += 20;
    DrawClassicRoute(context, media, hooks, left, right, brush, ink, muted, y);
    y += 34;
    // The transport (38): previous and next (36, glyph 20) 24 from the 36 white play circle.
    float cx = (rect.left + rect.right) / 2, cy = y + 19;
    auto key = [&](int id, float x, const char* glyph, bool circle) {
        DrawClassicControl(context, media, hooks, brush, ink, cy, id, x, glyph, circle);
    };
    key(ids.previous, cx - 60, "previous", false);
    key(ids.play, cx, media.playing ? "pause" : "play", true);
    key(ids.next, cx + 60, "next", false);
}

}  // namespace otb
