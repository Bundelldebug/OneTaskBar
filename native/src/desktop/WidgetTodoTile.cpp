// The reminder tile (C# TodoTile and TodoStore in InfoTileActions.cs). On the desktop C# creates it without the input
// (acceptsText false): the list from fullscreen-todo.json, a press on a circle finishes that item.
#include <algorithm>

#include "core/Log.h"
#include "gfx/Colours.h"
#include "desktop/WidgetTiles.h"
#include "system/GoogleTasks.h"
#include "ui/Draw.h"
#include "ui/Loc.h"

namespace otb {

using draw::Label;
using draw::TextHeight;

namespace {

std::wstring ShortDue(const std::wstring& iso) {
    if (iso.size() >= 10 && iso[4] == L'-' && iso[7] == L'-')
        return iso.substr(5, 2) + L"/" + iso.substr(8, 2);
    return iso;
}

}  // namespace

bool WidgetTile::FinishTodo(int index) {
    if (!google_tasks::CompleteAt(index)) {
        Log("widgets", "reminder not saved");
        return false;
    }
    return true;
}

bool WidgetTile::Scroll(int steps) {
    if (family != L"todo") return false;
    int next = std::clamp(listFirst - steps, 0, listLast);
    if (next == listFirst) return false;
    listFirst = next;
    return true;
}

void WidgetTile::DrawTodoHeader(ID2D1DeviceContext* context, const TileScheme& scheme, ID2D1SolidColorBrush* ink, float left, float right, float& top) {
    std::wstring header = loc::T(L"리마인더");
    Label(context, header, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
          D2D1::RectF(left, top, right - 54.f, top + 24), scheme.ink, false);
    if (google_tasks::Connected() && ink) {
        ink->SetColor(D2D1::ColorF(colour::kWidgetDone, 0.95f));
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(right - 56.f, top + 12.f), 3.2f, 3.2f), ink);
        ink->SetColor(scheme.ink);
    }
    D2D1_RECT_F addBox = D2D1::RectF(right - 48.f, top + 2.f, right, top + 22.f);
    if (ink) {
        ink->SetColor(D2D1::ColorF(scheme.ink.r, scheme.ink.g, scheme.ink.b, 0.14f));
        context->FillRoundedRectangle(D2D1::RoundedRect(addBox, 10.f, 10.f), ink);
        ink->SetColor(scheme.ink);
    }
    Label(context, L"+ 추가", 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, addBox, scheme.ink, false);
    spots.push_back(Spot{addBox, 299});
    top += 28.f;
}

void WidgetTile::DrawTodoRow(ID2D1DeviceContext* context, const TileScheme& scheme, ID2D1SolidColorBrush* ink, const google_tasks::Reminder& item,
                             int index, const D2D1_RECT_F& line) {
    const float left = line.left, right = line.right, y = line.top, bottom = line.bottom;
    const float middle = y + (bottom - y) / 2;
    if (ink) {
        ink->SetColor(scheme.ink);
        context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(left + 7.5f, middle), 6.5f, 6.5f), ink, 1.4f);
    }
    spots.push_back(Spot{D2D1::RectF(left, y, left + 18, bottom), 200 + index});
    std::wstring due = ShortDue(item.dueIso);
    float textRight = due.empty() ? right : right - 38.f;
    Label(context, item.title, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
          D2D1::RectF(left + 22, y, textRight, bottom), scheme.ink, false);
    if (!due.empty()) {
        Label(context, due, 10.f, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing,
              D2D1::RectF(textRight + 2.f, y, right, bottom), scheme.muted, false);
    }
}

void WidgetTile::DrawTodo(ID2D1DeviceContext* context, const TileScheme& scheme) {
    float w = Width(), h = Height();
    bool tall = rows == 2;
    float left = tall ? 14.f : 22.f, right = w - left, top = tall ? 12.f : 8.f, bottom = h - top;
    Com<ID2D1SolidColorBrush> ink;
    context->CreateSolidColorBrush(scheme.ink, ink.Put());
    if (tall) {
        DrawTodoHeader(context, scheme, ink.Get(), left, right, top);
    }
    std::vector<google_tasks::Reminder> items = google_tasks::List();
    float textHeight = TextHeight(L"가", 12, DWRITE_FONT_WEIGHT_NORMAL, 100, 40), row = std::max(15.f, textHeight) + 5.f;
    if (items.empty()) {
        listFirst = listLast = 0;
        float small = TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 100, 40);
        float y = tall ? top + 4.f : (top + bottom - small) / 2.f;
        D2D1_RECT_F emptyBox = D2D1::RectF(left, y, right, y + small + 8.f);
        Label(context, loc::T(L"눌러서 리마인더 추가"), 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, emptyBox, scheme.muted, false);
        spots.push_back(Spot{emptyBox, 299});
        return;
    }
    int visible = std::max(1, int((bottom - top) / row));
    listLast = std::max(0, int(items.size()) - visible);
    listFirst = std::min(listFirst, listLast);
    int shown = std::min(visible, int(items.size()) - listFirst);
    float y = tall ? top : std::max(top, (top + bottom - shown * row) / 2);
    context->PushAxisAlignedClip(D2D1::RectF(0, top, w, bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = listFirst; i < int(items.size()) && y < bottom; ++i, y += row) {
        DrawTodoRow(context, scheme, ink.Get(), items[size_t(i)], i, D2D1::RectF(left, y, right, y + row));
    }
    context->PopAxisAlignedClip();
}

}  // namespace otb
