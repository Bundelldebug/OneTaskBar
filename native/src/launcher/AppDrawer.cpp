#include "launcher/AppDrawer.h"

#include <algorithm>
#include <cmath>

#include "gfx/FrameClock.h"
#include "launcher/StartMenu.h"
#include "shell/AppWindows.h"
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"

namespace otb {

using draw::Inset;
using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

namespace {
// DIPs, from the C# DrawerWindow: root margin 24 20 24 16, header 42 (+20 below, 12 in from the sides), search 420 x 44
// (16 above) with the count (12 pt, 8 above) at the bottom, cells (720 - 64) / 6 x 112 in a centred grid.
constexpr float kLeft = 24, kTop = 20, kBottom = 16, kHeader = 42, kHeaderGap = 20, kSearchWidth = 420, kSearchHeight = 44;
constexpr float kCellHeight = 112;
constexpr int kColumns = 6;
}  // namespace

AppDrawer::AppDrawer() : LauncherPanel(L"One TaskBar · Native apps", 32) {}

AppDrawer::~AppDrawer() { FrameClock::Instance().Stop(&offset); }

void AppDrawer::Warm() {
    float s = surface.Scale();
    std::vector<std::pair<std::wstring, int>> wanted;
    for (const auto& tile : LoadAppScreen()) {
        if (!tile.Folder()) {
            wanted.emplace_back(tile.IconSource(), int(48 * s + .5f));
            continue;
        }
        // Category folders show nine at 16, hand-made ones four at round(13 x 64 / 40) = 21.
        bool category = tile.key.rfind(L"folder:auto:", 0) == 0;
        size_t shown = category ? 9 : 4;
        for (size_t i = 0; i < tile.children.size() && i < shown; ++i)
            wanted.emplace_back(tile.children[i].IconSource(), int((category ? 16 : 21) * s + .5f));
    }
    Icons::Prefetch(wanted);
}

void AppDrawer::Load() {
    tiles = LoadAppScreen();
    names.clear();
    auto catalog = LoadCatalogNames();
    for (const auto& tile : tiles) {
        if (!tile.Folder()) {
            std::wstring known = CatalogName(catalog, tile);
            if (known != tile.name) names[tile.key] = known;
            continue;
        }
        for (const auto& child : tile.children) {
            std::wstring known = CatalogName(catalog, child);
            if (known != child.name) names[child.key] = known;
        }
    }
    openFolder.clear();
    offset = Tween{};
    offset.value = 0;
    scrollTarget = 0;
}

const std::vector<StartTile>& AppDrawer::Current() const {
    if (!openFolder.empty())
        for (const auto& tile : tiles)
            if (tile.Folder() && tile.key == openFolder) return tile.children;
    return tiles;
}

const std::wstring& AppDrawer::NameOf(const StartTile& tile) const {
    auto found = names.find(tile.key);
    return found != names.end() ? found->second : tile.name;
}

int AppDrawer::LeafCount() const {
    int count = 0;
    for (const auto& tile : tiles) count += tile.Folder() ? int(tile.children.size()) : 1;
    return count;
}

void AppDrawer::Content(ID2D1DeviceContext* context) {
    float right = width - kLeft;
    // Header: "앱" (22 semibold) and the "닫기" pill (Paint.Action, 13 pt, 32 high).
    float headerTop = kTop;
    Label(context, L"앱", 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kLeft + 12, headerTop, right - 12, headerTop + kHeader),
          material::Text(), false);
    std::wstring closeText = L"닫기";
    float pill = TextWidth(closeText, 13, DWRITE_FONT_WEIGHT_NORMAL) + 24;
    D2D1_RECT_F close = D2D1::RectF(right - 12 - pill, headerTop + 5, right - 12, headerTop + 37);
    Press(context, kClose, close, [&] {
        material::Card(context, close, 16);
        Label(context, closeText, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, close, material::Text(), false);
    });

    // Bottom: the app count, and the search field above it.
    std::wstring countText = std::to_wstring(openFolder.empty() ? LeafCount() : int(Current().size())) + L"개 앱";
    float countHeight = std::max(16.f, TextHeight(countText, 12, DWRITE_FONT_WEIGHT_NORMAL, 400, 40));
    float countTop = height - kBottom - countHeight;
    Label(context, countText, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(kLeft, countTop, right, countTop + countHeight),
          material::Muted(), false);
    float searchWidth = std::max(200.f, std::min(kSearchWidth, width - 112));
    float searchTop = countTop - 8 - kSearchHeight;
    D2D1_RECT_F field = D2D1::RectF((width - searchWidth) / 2, searchTop, (width + searchWidth) / 2, searchTop + kSearchHeight);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0x20 / 255.f), brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(field, 22, 22), brush.Get());
    brush->SetColor(D2D1::ColorF(0x7F / 255.f, 0x8B / 255.f, 0x9B / 255.f, 0x50 / 255.f));
    context->DrawRoundedRectangle(D2D1::RoundedRect(Inset(field, .5f, .5f), 21.5f, 21.5f), brush.Get(), 1);
    glyphs::Draw(context, "search", material::Text(), D2D1::Point2F(field.left + 14 + 13, searchTop + kSearchHeight / 2), 18);
    Label(context, L"앱, 설정 및 파일 검색", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
          D2D1::RectF(field.left + 14 + 26 + 6, searchTop, field.right - 40, searchTop + kSearchHeight), material::Muted(), false);
    Spot(kSearch, field);

    // The grid between the header and the search field; an open folder puts its heading (42, 8 below) on top.
    float top = headerTop + kHeader + kHeaderGap, bottom = searchTop - 16;
    if (!openFolder.empty()) {
        D2D1_RECT_F back = D2D1::RectF(kLeft + 6, top, kLeft + 42, top + 42);
        Press(context, kFolderBack, back, [&] { glyphs::Draw(context, "back", material::Text(), D2D1::Point2F(back.left + 18, top + 21), 20); });
        std::wstring title;
        for (const auto& tile : tiles)
            if (tile.key == openFolder) title = tile.name;
        Label(context, title, 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kLeft + 6 + 40 + 5, top, right - 6, top + 42),
              material::Text(), false);
        top += 42 + 8;
    }
    const auto& list = Current();
    int columns = std::max(1, std::min(kColumns, int(std::floor((width - 64) / 104))));
    float cellWidth = std::max(64.f, (width - 64) / columns);
    float gridLeft = (width - cellWidth * columns) / 2;
    int rows = (int(list.size()) + columns - 1) / columns;
    scrollMax = std::max(0.f, rows * kCellHeight - (bottom - top));
    float scroll = std::clamp(offset.value, 0.f, scrollMax);
    context->PushAxisAlignedClip(D2D1::RectF(0, top, width, bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < int(list.size()); ++i) {
        float x = gridLeft + (i % columns) * cellWidth, y = top + (i / columns) * kCellHeight - scroll;
        if (y + kCellHeight < top || y > bottom) continue;
        D2D1_RECT_F cell = D2D1::RectF(x + 2, y + 2, x + cellWidth - 2, y + kCellHeight - 2);
        Press(context, kTiles + i, cell, [&] { DrawTile(context, list[i], cell); });
    }
    context->PopAxisAlignedClip();
}

void AppDrawer::DrawTile(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& cell) {
    // Cell: padding 7 4; an app icon at 48 (7 above and below) or a folder at 64 (-1 above and below), then the name at
    // 12 pt, centred, wrapped, 34 DIP at most.
    float cx = (cell.left + cell.right) / 2;
    float scale = surface.Scale();
    float labelTop;
    if (tile.Folder()) {
        D2D1_RECT_F icon = D2D1::RectF(cx - 32, cell.top + 4 - 1, cx + 32, cell.top + 4 - 1 + 64);
        DrawFolderIcon(context, tile, icon, scale);
        labelTop = icon.bottom - 1;
    } else {
        D2D1_RECT_F icon = D2D1::RectF(cx - 24, cell.top + 4 + 7, cx + 24, cell.top + 4 + 7 + 48);
        if (auto* bitmap = Icons::Get(context, tile.IconSource(), int(48 * scale + .5f), tile.Identity()))
            context->DrawBitmap(bitmap, icon, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        labelTop = icon.bottom + 7;
    }
    Label(context, NameOf(tile), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(cell.left + 7, labelTop, cell.right - 7, labelTop + 34),
          material::Text(), true, true);
}

void AppDrawer::ScrollTo(float target) {
    scrollTarget = std::clamp(target, 0.f, scrollMax);
    offset.Start(scrollTarget, .135, 1);
    FrameClock::Instance().Run(&offset, [this](double seconds) {
        offset.Step(seconds);
        Render();
        return offset.Moving();
    });
}

void AppDrawer::Wheel(int delta) {
    // SmoothScrollViewer.Distance: three lines of 16 DIP per notch; a moving scroll keeps adding to its target.
    float step = -delta / 120.f * 3 * 16;
    float from = offset.Moving() && (step > 0) == (scrollTarget > offset.value) ? scrollTarget : offset.value;
    ScrollTo(from + step);
}

bool AppDrawer::Back() {
    if (openFolder.empty()) return false;
    openFolder.clear();
    offset = Tween{};
    offset.value = 0;
    ResetPresses();
    Render();
    return true;
}

void AppDrawer::Pressed(int id) {
    const auto& list = Current();
    if (id >= kTiles) {
        int index = id - kTiles;
        if (index >= int(list.size())) return;
        const StartTile tile = list[index];
        if (tile.Folder()) {
            openFolder = tile.key;
            offset = Tween{};
            offset.value = 0;
            ResetPresses();
            Render();
            return;
        }
        Close();
        LaunchApp(AppsFolderId(tile.appId) ? tile.appId : L"", tile.target.empty() ? tile.executable : tile.target);
        return;
    }
    switch (id) {
    case kClose:
        Close();
        break;
    case kFolderBack:
        Back();
        break;
    case kSearch:
        if (search) {
            search();
        } else {
            Close();
            shell::WindowsKey('S');
        }
        break;
    default:
        break;
    }
}

}  // namespace otb
