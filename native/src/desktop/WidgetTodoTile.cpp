// The reminder tile (C# TodoTile and TodoStore in InfoTileActions.cs). On the desktop C# creates it without the input
// (acceptsText false): the list from fullscreen-todo.json, a press on a circle finishes that item.
#include <algorithm>

#include "core/Json.h"
#include "core/Log.h"
#include "desktop/WidgetTiles.h"
#include "shell/DataStore.h"
#include "ui/Draw.h"

namespace otb {

using draw::Label;
using draw::TextHeight;

namespace {

constexpr wchar_t kTodoFile[] = L"fullscreen-todo.json";
constexpr size_t kTodoLimit = 50, kTodoText = 120;

// TodoStore.Load: strings that are not blank, trimmed and cut, 50 at most.
std::vector<std::wstring> TodoItems() {
    Json file;
    std::vector<std::wstring> items;
    if (!data::Load(kTodoFile, file)) return items;
    for (const auto& value : file.Items()) {
        std::wstring text = value.String();
        size_t first = text.find_first_not_of(L" \t\r\n"), last = text.find_last_not_of(L" \t\r\n");
        if (first == std::wstring::npos) continue;
        items.push_back(text.substr(first, std::min(last - first + 1, kTodoText)));
        if (items.size() >= kTodoLimit) break;
    }
    return items;
}

}  // namespace

bool WidgetTile::FinishTodo(int index) {
    std::vector<std::wstring> items = TodoItems();
    if (index < 0 || size_t(index) >= items.size()) return false;
    items.erase(items.begin() + index);
    Json next = Json::Array();
    for (const auto& item : items) next.Push(Json::Of(item));
    if (!data::Save(kTodoFile, next)) {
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

void WidgetTile::DrawTodo(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // Two rows: margin 14,12, "리마인더" (13 semibold) in a 26 header, the rows under it. One row: margin 22,8, the rows
    // centred. A row: a 15 circle (1.4 ink) 7 before the words (12, ellipsis), 2 above and below.
    float w = Width(), h = Height();
    bool tall = rows == 2;
    float left = tall ? 14.f : 22.f, right = w - left, top = tall ? 12.f : 8.f, bottom = h - top;
    if (tall) {
        Label(context, L"리마인더", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, top, right, top + 26), scheme.ink, false);
        top += 26;
    }
    std::vector<std::wstring> items = TodoItems();
    float textHeight = TextHeight(L"가", 12, DWRITE_FONT_WEIGHT_NORMAL, 100, 40), row = std::max(15.f, textHeight) + 4;
    if (items.empty()) {
        listFirst = listLast = 0;
        float small = TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 100, 40);
        float y = tall ? top : (top + bottom - small) / 2;
        Label(context, L"전체화면 미디어에서 추가", 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, y, right, y + small), scheme.muted, false);
        return;
    }
    int visible = std::max(1, int((bottom - top) / row));
    listLast = std::max(0, int(items.size()) - visible);
    listFirst = std::min(listFirst, listLast);
    int shown = std::min(visible, int(items.size()) - listFirst);
    float y = tall ? top : std::max(top, (top + bottom - shown * row) / 2);
    context->PushAxisAlignedClip(D2D1::RectF(0, top, w, bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    Com<ID2D1SolidColorBrush> ink;
    context->CreateSolidColorBrush(scheme.ink, ink.Put());
    // One more row than fits, so a cut row shows that there is more.
    for (int i = listFirst; i < int(items.size()) && y < bottom; ++i, y += row) {
        float middle = y + row / 2;
        if (ink) context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(left + 7.5f, middle), 6.8f, 6.8f), ink.Get(), 1.4f);
        spots.push_back(Spot{D2D1::RectF(left, y, left + 15, y + row), 200 + i});
        Label(context, items[size_t(i)], 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 22, y, right, y + row), scheme.ink, false);
    }
    context->PopAxisAlignedClip();
}

}  // namespace otb
