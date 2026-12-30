// The player and search tiles (C# PlayerTile, SearchTile in InfoTileActions.cs).
#include <algorithm>

#include "desktop/WidgetTiles.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {

using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

void WidgetTile::DrawPlayerArt(ID2D1DeviceContext*& context, auto& scheme, float& width, float& height, bool& active,
    std::wstring& text, auto& brush) {
    D2D1_RECT_F art;
    float side, sideRight, sideTop, sideBottom;
    if (rows == 2) {
        art = D2D1::RectF(0, 0, width, height - 70);
        brush->SetColor(scheme.surface);
        context->FillRectangle(D2D1::RectF(0, height - 70, width, height), brush.Get());
        brush->SetColor(scheme.track);
        if (cover) draw::Cover(context, cover.Get(), art, 0);
        else context->FillRectangle(art, brush.Get());
        side = 10;
        sideRight = width - 10;
        sideTop = height - 70;
        sideBottom = height;
    } else {
        art = D2D1::RectF(10, (height - 68) / 2, 78, (height + 68) / 2);
        if (cover) draw::Cover(context, cover.Get(), art, 34);
        else context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(44, height / 2), 34, 34), brush.Get());
        side = 90;
        sideRight = width - 24;
        sideTop = 0;
        sideBottom = height;
    }
    if (active && !media->appId.empty()) spots.push_back(Spot{art, kAskApp});
    // The words and the keys as one centred stack.
    float titleHeight = TextHeight(L"가", 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, 400, 40), stack = titleHeight + (rows == 2 ? 2 : 0) + 38;
    float top = sideTop + (sideBottom - sideTop - stack) / 2;
    Label(context, text, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(side, top, sideRight, top + titleHeight), scheme.ink, false);
    float keysTop = top + titleHeight + (rows == 2 ? 2 : 0), middle = (side + sideRight) / 2;
    const char* kinds[] = {"previous", active && media->playing ? "pause" : "play", "next"};
    float sizes[] = {18, 22, 18};
    for (int i = 0; i < 3; ++i) {
        float left = middle - 57 + i * 38;
        D2D1_RECT_F key = D2D1::RectF(left, keysTop, left + 38, keysTop + 38);
        glyphs::Draw(context, kinds[i], scheme.ink, D2D1::Point2F(left + 19, keysTop + 19), sizes[i]);
        spots.push_back(Spot{key, kAskPrevious + i});
    }
}

void WidgetTile::DrawPlayer(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // PlayerTile: the cover (the track colour without one; a press opens the playing app), "title - artist" (12
    // semibold, "미디어 없음" when nothing plays) and previous / play-pause / next keys of 38 (glyphs 18 / 22 / 18).
    // 4 x 1: a 68 circle 10 in from the left, the words and keys centred in the rest (90 in, 24 from the right).
    // 2 x 2: the cover over the top, a 70-high panel on the surface colour below.
    float w = Width(), h = Height();
    bool active = media && media->active;
    std::wstring text = !active ? L"미디어 없음" : media->artist.empty() ? media->title : media->title + L" - " + media->artist;
    if (!active) {
        cover.Reset();
        coverVersion = ~0u;
    } else if (coverVersion != media->version) {
        cover.Reset();
        coverVersion = media->version;
        if (media->cover) context->CreateBitmapFromWicBitmap(media->cover.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(cover.Put()));
    }
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(scheme.track, brush.Put());
    if (!brush) return;
    DrawPlayerArt(context, scheme, w, h, active, text, brush);
}

void WidgetTile::DrawSearch(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // SearchTile: the search glyph (26) and "앱, 파일, 설정 검색" (14, faint; "검색" when narrow) 18 in from the sides,
    // stretched when four wide and centred otherwise; the whole tile opens the search.
    float w = Width(), h = Height();
    bool wide = columns == 4;
    const wchar_t* hint = wide ? L"앱, 파일, 설정 검색" : L"검색";
    float hintWidth = TextWidth(hint, 14, DWRITE_FONT_WEIGHT_NORMAL) + 1, content = 26 + 10 + hintWidth;
    float left = wide ? 18 : std::max(18.f, (w - content) / 2);
    glyphs::Draw(context, "search", scheme.ink, D2D1::Point2F(left + 13, h / 2), 26);
    Label(context, hint, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 36, 0, w - 18, h), scheme.muted, false);
    spots.push_back(Spot{D2D1::RectF(0, 0, w, h), kAskSearch});
}

}  // namespace otb
