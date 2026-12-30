#include "launcher/AppDrawer.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <cmath>

#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

bool AppDrawer::SolidPlate(D2D1_COLOR_F& color) const {
    if (!DexReference()) return false;
    color = style::Dark() ? D2D1::ColorF(colour::kSheetDark, .9f) : D2D1::ColorF(colour::kSheetLight, .83f);
    return true;
}

void AppDrawer::DrawReferenceCell(ID2D1DeviceContext*& context, auto& list, size_t& index, D2D1_RECT_F& cell, bool& dim) {
    drag.Draw(context, list[index].key, [&] {
        Press(context, kTiles + int(index), cell, [&] {
            if (dim) context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                            D2D1::IdentityMatrix(), .45f), nullptr);
            DrawTile(context, list[index], cell);
            if (dim) context->PopLayer();
        });
    });
}

void AppDrawer::DrawReferenceFooter(ID2D1DeviceContext* context, float searchTop, const D2D1_COLOR_F& soft) {
    float searchWidth = std::min(208.f, width - 64);
    D2D1_RECT_F field = D2D1::RectF((width - searchWidth) / 2, searchTop, (width + searchWidth) / 2, searchTop + 34);
    RevealRow(context, 7, [&] {
        if (BarCarried()) searchField.drawn = field;
        else searchField.Draw(context, field, Arrived(), true);
    });
    Spot(kSearch, field);
    std::wstring count = std::to_wstring(openFolder.empty() ? LeafCount() : int(Current().size()));
    draw::Label(context, count, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(22, searchTop + 8, field.left - 8, searchTop + 26), soft, false);
}

void AppDrawer::DrawReferenceColumns(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, float& top, float& right) {
    constexpr float pitchY = 84;
    int columns = std::clamp(int((width - 40) / 76), 1, 8);
    float pitchX = (width - 40) / columns;
    float gridLeft = (width - pitchX * columns) / 2;
    const auto& list = Current();
    float rows = float((list.size() + columns - 1) / columns);
    float searchTop = height - 48, bottom = searchTop - 8;
    scrollMax = std::max(0.f, rows * pitchY - (bottom - top));
    float scroll = std::clamp(offset.value, 0.f, scrollMax);
    D2D1_RECT_F view = D2D1::RectF(0, top, width, bottom);
    drag.Begin(L"apps-layout.json", openFolder, view,
               openFolder.empty() ? D2D1::RectF() : D2D1::RectF(20, top - 44, right, top - 8));
    auto cellAt = [&](size_t i) {
        float x = gridLeft + (i % columns) * pitchX;
        float y = top + (i / columns) * pitchY - scroll;
        return D2D1::RectF(x + 2, y + 2, x + pitchX - 2, y + pitchY - 2);
    };
    for (size_t i = 0; i < list.size(); ++i) drag.Slot(list[i].key, list[i].Folder(), cellAt(i));
    size_t firstSpot = SpotCount();
    viewer.Begin(context, view, scroll, rows * pitchY);
    for (size_t i = 0; i < list.size(); ++i) {
        D2D1_RECT_F cell = cellAt(i);
        if (!drag.Dragging() && (cell.bottom < top || cell.top > bottom)) continue;
        bool dim = showHidden && !list[i].Folder() && IsHidden(list[i].key);
        RevealRow(context, int(i / columns), [&] {
            DrawReferenceCell(context, list, i, cell, dim);
        });
    }
    viewer.End(context);
    ClipSpots(firstSpot, view);
    DrawReferenceFooter(context, searchTop, soft);
}

void AppDrawer::DrawReferenceGrid(ID2D1DeviceContext* context) {
    D2D1_COLOR_F ink = style::Dark() ? material::Text() : D2D1::ColorF(colour::kSheetInk);
    D2D1_COLOR_F soft = ink;
    soft.a = .58f;
    float right = width - 20, top = 14;
    int hiddenCount = HiddenPresent();
    if (hiddenCount > 0 || showHidden) top += 32;
    if (!openFolder.empty()) {
        D2D1_RECT_F back = D2D1::RectF(20, top, 52, top + 36);
        Press(context, kFolderBack, back, [&] { glyphs::Draw(context, "back", ink, D2D1::Point2F(36, top + 18), 18); });
        D2D1_RECT_F name = D2D1::RectF(58, top, right - 12, top + 36);
        folderName.Draw(context, name, !style::Dark());
        Spot(kFolderName, name);
        top += 44;
    }
    DrawReferenceColumns(context, soft, top, right);
    if (hiddenCount > 0 || showHidden) {
        std::wstring text = showHidden ? L"숨긴 앱 감추기" : L"숨긴 앱 " + std::to_wstring(hiddenCount) + (loc::Korean() ? L"개" : L"");
        D2D1_RECT_F toggle = D2D1::RectF(20, 8, right - 32, 38);
        Press(context, kHiddenToggle, toggle, [&] {
            draw::Label(context, text, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, toggle, ink, false);
        });
    }
    D2D1_RECT_F close = D2D1::RectF(width - 30, 4, width - 6, 28);
    Press(context, kClose, close, [&] { glyphs::Draw(context, "close", soft, D2D1::Point2F(width - 18, 16), 12); });
}

}  // namespace otb
