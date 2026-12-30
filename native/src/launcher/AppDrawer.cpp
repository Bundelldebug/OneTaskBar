#include "dock/Dock.h"
#include "gfx/Colours.h"
#include "launcher/AppDrawer.h"
#include "ui/Loc.h"

#include <algorithm>
#include <cmath>

#include "gfx/FrameClock.h"
#include "launcher/FolderIcon.h"
#include "launcher/FolderMenu.h"
#include "shell/DataStore.h"
#include "shell/AppWindows.h"
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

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

AppDrawer::AppDrawer() : AdaptiveLauncher(L"One TaskBar · apps", 32) {
    searchField.redraw = [this] {
        if (surface.Visible()) Render();
    };
    searchField.handOver = [this](const std::wstring& text) {
        if (search) search(text);
    };
    TileDrag::Host dragging;
    dragging.pin = [this](const std::wstring& key, POINT point) {
        for (const auto& tile : Current())
            if (tile.key == key) return Dock::PinTileAt(tile, point);
        return false;
    };
    dragging.render = [this] {
        if (surface.Visible()) Render();
    };
    dragging.resetPresses = [this] { ResetPresses(); };
    dragging.draw = [this](ID2D1DeviceContext* context, const std::wstring& key, const D2D1_RECT_F& box) {
        for (const auto& tile : Current())
            if (tile.key == key) DrawTile(context, tile, box);
    };
    dragging.changed = [this](bool closeFolder) {
        if (closeFolder) openFolder.clear();
        ReloadTiles();
    };
    dragging.scroll = [this](float delta) {
        scrollTarget = std::clamp(offset.value + delta, 0.f, scrollMax);
        offset = Tween{};
        offset.value = offset.from = offset.to = scrollTarget;
    };
    drag.Bind(surface.Handle(), std::move(dragging));
    folderName.redraw = [this] {
        if (surface.Visible()) Render();
    };
    folderName.rename = [this](const std::wstring& folder, const std::wstring& name) {
        if (data::RenameFolder(L"apps-layout.json", folder, name)) ReloadTiles();
    };
}

AppDrawer::~AppDrawer() { FrameClock::Instance().Stop(&offset); }

void AppDrawer::Warm() {
    float scale = surface.Scale();
    std::vector<std::pair<std::wstring, int>> wanted;
    const float edge = DexReference() ? 52.f : 48.f;
    int slots = 0;
    for (const auto& tile : LoadAppScreen()) {
        if (++slots > 42)
            break;
        if (!tile.Folder()) {
            wanted.emplace_back(tile.IconSource(), int(edge * scale + .5f));
            continue;
        }
        // Use the same pixel sizes as DrawFolderIcon.
        bool category = tile.key.rfind(L"folder:auto:", 0) == 0;
        size_t shown = category ? 9 : 4;
        for (size_t i = 0; i < tile.children.size() && i < shown; ++i)
            wanted.emplace_back(tile.children[i].IconSource(), int(edge * (category ? .25f : .325f) * scale + .5f));
    }
    Icons::Prefetch(wanted);
}

void AppDrawer::ResolveNames() {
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
}

void AppDrawer::AppsChanged() {
    if (surface.Visible()) ReloadTiles();
}

void AppDrawer::Load() {
    EndLayout();
    if (opened) opened();
    tiles = LoadAppScreen();
    ResolveNames();
    hidden = data::HiddenApps();
    showHidden = false;
    openFolder.clear();
    folderName.Show(L"", L"");
    searchField.Reset(surface.Handle());
    Refilter();
    offset = Tween{};
    offset.value = 0;
    scrollTarget = 0;
}

bool AppDrawer::ProbeFolder(bool edit) {
    for (const auto& tile : tiles)
        if (tile.Folder()) {
            OpenFolder(tile.key);
            if (edit) EditName();
            return true;
        }
    return false;
}

void AppDrawer::OpenFolder(const std::wstring& key) {
    openFolder = key;
    std::wstring title;
    for (const auto& tile : tiles)
        if (tile.key == key) title = tile.name;
    folderName.Show(key, title);
    Refilter();
    offset = Tween{};
    offset.value = 0;
    scrollTarget = 0;
    ResetPresses();
    Refit();
}

void AppDrawer::CommitName() {
    if (!folderName.Focused()) return;
    folderName.Commit(surface.Handle());
    if (surface.Visible()) {
        searchField.Focus(surface.Handle());
        Render();
    }
}

void AppDrawer::EditName() {
    searchField.Unfocus(surface.Handle());
    folderName.Edit(surface.Handle());
}

void AppDrawer::ReloadTiles() {
    std::wstring folder = openFolder;
    float scroll = offset.value;
    tiles = LoadAppScreen();
    ResolveNames();
    hidden = data::HiddenApps();
    if (HiddenPresent() == 0) showHidden = false;
    Refilter();
    // A folder that went or has nothing to show closes.
    std::wstring title;
    bool there = false;
    for (const auto& tile : tiles)
        if (tile.Folder() && tile.key == folder) {
            there = true;
            title = tile.name;
        }
    if (!folder.empty() && (!there || view.empty())) {
        OpenFolder(L"");
        return;
    }
    folderName.Show(folder, title);
    // The scroll stays (the next drawing clamps it).
    offset = Tween{};
    offset.value = scrollTarget = scroll;
    ResetPresses();
    Refit();
}

bool AppDrawer::Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == WM_CAPTURECHANGED) drag.Cancel();
    if (folderName.Message(surface.Handle(), message, w, l, result)) {
        if (message == WM_KEYDOWN && w == VK_RETURN) searchField.Focus(surface.Handle());
        return true;
    }
    return searchField.Message(surface.Handle(), message, w, l, result);
}

const std::vector<StartTile>& AppDrawer::Current() const { return view; }

bool AppDrawer::IsHidden(const std::wstring& key) const {
    for (const auto& item : hidden)
        if (_wcsicmp(item.c_str(), key.c_str()) == 0) return true;
    return false;
}

int AppDrawer::HiddenPresent() const {
    int count = 0;
    for (const auto& tile : tiles) {
        if (!tile.Folder()) count += IsHidden(tile.key) ? 1 : 0;
        for (const auto& child : tile.children) count += IsHidden(child.key) ? 1 : 0;
    }
    return count;
}

void AppDrawer::Refilter() {
    const std::vector<StartTile>* source = &tiles;
    if (!openFolder.empty())
        for (const auto& tile : tiles)
            if (tile.Folder() && tile.key == openFolder) source = &tile.children;
    view.clear();
    for (const auto& tile : *source) {
        if (showHidden || hidden.empty()) {
            view.push_back(tile);
        } else if (!tile.Folder()) {
            if (!IsHidden(tile.key)) view.push_back(tile);
        } else {
            StartTile folder = tile;
            folder.children.clear();
            for (const auto& child : tile.children)
                if (!IsHidden(child.key)) folder.children.push_back(child);
            if (!folder.children.empty()) view.push_back(folder);
        }
    }
}

const std::wstring& AppDrawer::NameOf(const StartTile& tile) const {
    auto found = names.find(tile.key);
    return found != names.end() ? found->second : tile.name;
}

int AppDrawer::LeafCount() const {
    int count = 0;
    for (const auto& tile : tiles) count += tile.Folder() ? int(tile.children.size()) : 1;
    if (!showHidden) count -= HiddenPresent();
    return count;
}

void AppDrawer::DrawAppColumns(ID2D1DeviceContext*& context, float& right, float& bottom, float& top) {
    const auto& list = Current();
    int columns = std::max(1, std::min(kColumns, int(std::floor((width - 64) / 104))));
    float cellWidth = std::max(64.f, (width - 64) / columns);
    float gridLeft = (width - cellWidth * columns) / 2;
    int rows = (int(list.size()) + columns - 1) / columns;
    scrollMax = std::max(0.f, rows * kCellHeight - (bottom - top));
    float scroll = std::clamp(offset.value, 0.f, scrollMax);
    drag.Begin(L"apps-layout.json", openFolder, D2D1::RectF(0, top, width, bottom),
               openFolder.empty() ? D2D1::RectF() : D2D1::RectF(kLeft, top - 50, right, top - 8));
    for (int i = 0; i < int(list.size()); ++i) {
        float x = gridLeft + (i % columns) * cellWidth, y = top + (i / columns) * kCellHeight - scroll;
        drag.Slot(list[i].key, list[i].Folder(), D2D1::RectF(x + 2, y + 2, x + cellWidth - 2, y + kCellHeight - 2));
    }
    const size_t scrolled = SpotCount();
    const D2D1_RECT_F scrolledView = D2D1::RectF(0, top, width, bottom);
    viewer.Begin(context, scrolledView, scroll, rows * kCellHeight);
    for (int i = 0; i < int(list.size()); ++i) {
        float x = gridLeft + (i % columns) * cellWidth, y = top + (i / columns) * kCellHeight - scroll;
        // A tile sliding under the drag may come from outside the shown rows.
        if (!drag.Dragging() && (y + kCellHeight < top || y > bottom)) continue;
        D2D1_RECT_F cell = D2D1::RectF(x + 2, y + 2, x + cellWidth - 2, y + kCellHeight - 2);
        // Shown hidden apps are dimmed to 45 %.
        bool dim = showHidden && !list[i].Folder() && IsHidden(list[i].key);
        drag.Draw(context, list[i].key, [&] {
            Press(context, kTiles + i, cell, [&] {
                if (dim) context->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .45f), nullptr);
                DrawTile(context, list[i], cell);
                if (dim) context->PopLayer();
            });
        });
    }
    viewer.End(context);
    ClipSpots(scrolled, scrolledView);
}

void AppDrawer::DrawDrawerHeader(ID2D1DeviceContext*& context, float& right, float& headerTop) {
    Label(context, L"앱", 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kLeft + 12, headerTop, right - 12, headerTop + kHeader),
          material::Text(), false);
    std::wstring closeText = L"닫기";
    float pill = TextWidth(closeText, 13, DWRITE_FONT_WEIGHT_NORMAL) + 24;
    D2D1_RECT_F close = D2D1::RectF(right - 12 - pill, headerTop + 5, right - 12, headerTop + 37);
    Press(context, kClose, close, [&] {
        material::Card(context, close, 16);
        Label(context, closeText, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, close, material::Text(), false);
    }, 16);
    // "숨긴 앱 N개" / "숨긴 앱 감추기" (Paint.Action, 32 high, 8 left of the close pill) while there are hidden apps.
    int hiddenCount = HiddenPresent();
    if (hiddenCount > 0 || showHidden) {
        std::wstring toggleText = showHidden ? L"숨긴 앱 감추기" : L"숨긴 앱 " + std::to_wstring(hiddenCount) + (loc::Korean() ? L"개" : L"");
        float togglePill = TextWidth(toggleText, 13, DWRITE_FONT_WEIGHT_NORMAL) + 24;
        D2D1_RECT_F toggle = D2D1::RectF(close.left - 8 - togglePill, headerTop + 5, close.left - 8, headerTop + 37);
        Press(context, kHiddenToggle, toggle, [&] {
            material::Card(context, toggle, 16);
            Label(context, toggleText, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, toggle, material::Text(), false);
        }, 16);
    }
}

D2D1_SIZE_F AppDrawer::NaturalSize() {
    const bool dex = DexReference();
    const int columns = dex ? 8 : kColumns;
    const int rows = (int(Current().size()) + columns - 1) / columns;
    const bool hiddenRow = HiddenPresent() > 0 || showHidden;
    float header = dex ? 70.f : 186.f;
    if (dex && hiddenRow) header += 32;
    if (!openFolder.empty()) header += dex ? 44 : 50;
    const float natural = header + std::max(1, rows) * (dex ? 84.f : kCellHeight);
    return D2D1::SizeF(dex ? 656.f : 720.f, std::clamp(natural, 300.f, dex ? 604.f : 680.f));
}

void AppDrawer::Content(ID2D1DeviceContext* context) {
    if (DexReference()) {
        DrawReferenceGrid(context);
        return;
    }
    float right = width - kLeft;
    // Header: "앱" (22 semibold) and the "닫기" pill (Paint.Action, 13 pt, 32 high).
    float headerTop = kTop;
    DrawDrawerHeader(context, right, headerTop);

    // Bottom: the app count, and the search field above it.
    std::wstring countText = std::to_wstring(openFolder.empty() ? LeafCount() : int(Current().size())) + L"개 앱";
    float countHeight = std::max(16.f, TextHeight(countText, 12, DWRITE_FONT_WEIGHT_NORMAL, 400, 40));
    float countTop = height - kBottom - countHeight;
    Label(context, countText, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(kLeft, countTop, right, countTop + countHeight),
          material::Muted(), false);
    float searchWidth = std::max(200.f, std::min(kSearchWidth, width - 112));
    float searchTop = countTop - 8 - kSearchHeight;
    D2D1_RECT_F field = D2D1::RectF((width - searchWidth) / 2, searchTop, (width + searchWidth) / 2, searchTop + kSearchHeight);
    if (BarCarried()) searchField.drawn = field;
    else searchField.Draw(context, field, Arrived());
    Spot(kSearch, field);

    // The grid between the header and the search field; an open folder puts its heading (42, 8 below) on top.
    float top = headerTop + kHeader + kHeaderGap, bottom = searchTop - 16;
    if (!openFolder.empty()) {
        D2D1_RECT_F back = D2D1::RectF(kLeft + 6, top, kLeft + 42, top + 42);
        Press(context, kFolderBack, back, [&] { glyphs::Draw(context, "back", material::Text(), D2D1::Point2F(back.left + 18, top + 21), 20); });
        D2D1_RECT_F nameBox = D2D1::RectF(kLeft + 6 + 40 + 5, top + 1, right - 6, top + 41);
        folderName.Draw(context, nameBox);
        Spot(kFolderName, nameBox);
        top += 42 + 8;
    }
    DrawAppColumns(context, right, bottom, top);
}

void AppDrawer::DrawTile(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& cell) {
    // Apps and both folder kinds share the same 48-DIP icon slot and label baseline.
    float cx = (cell.left + cell.right) / 2;
    float scale = surface.Scale();
    bool reference = DexReference();
    const bool dexReference = reference;
    float edge = dexReference ? 52.f : reference ? 44.f : 48.f;
    float iconTop = cell.top + (reference ? 5.f : 11.f);
    D2D1_RECT_F icon = D2D1::RectF(cx - edge / 2, iconTop, cx + edge / 2, iconTop + edge);
    if (tile.Folder()) {
        DrawFolderIcon(context, tile, icon, scale, surface.Handle());
    } else {
        if (auto* bitmap = Icons::Tile(context, tile, int(edge * scale + .5f), surface.Handle()))
            context->DrawBitmap(bitmap, icon, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    float labelTop = icon.bottom + (dexReference ? 3.f : reference ? 4.f : 7.f);
    D2D1_COLOR_F ink = reference && !style::Dark() ? D2D1::ColorF(colour::kSheetInk) : material::Text();
    Label(context, NameOf(tile), reference ? 10.5f : 12.f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
            D2D1::RectF(cell.left + (reference ? 2.f : 7.f), labelTop, cell.right - (reference ? 2.f : 7.f), labelTop + (dexReference ? 18.f : reference ? 28.f : 34.f)),
            ink, !dexReference, true);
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
    if (drag.Cancel()) return true;
    if (openFolder.empty()) return false;
    CommitName();
    OpenFolder(L"");
    return true;
}

void AppDrawer::HandleDrawerAction(int& id) {
    switch (id) {
    case kClose:
        Close();
        break;
    case kHiddenToggle:
        showHidden = !showHidden;
        Refilter();
        Refit();
        break;
    case kFolderBack:
        Back();
        break;
    case kSearch:
        if (search) {
            search(L"");
        } else {
            Close();
            shell::WindowsKey('S');
        }
        break;
    default:
        break;
    }
}

void AppDrawer::Pressed(int id) {
    if (id == kFolderName) {
        EditName();
        return;
    }
    CommitName();
    const auto& list = Current();
    if (id >= kTiles) {
        int index = id - kTiles;
        if (index >= int(list.size())) return;
        const StartTile tile = list[index];
        if (tile.Folder()) {
            OpenFolder(tile.key);
            return;
        }
        Close();
        LaunchApp(AppsFolderId(tile.appId) ? tile.appId : L"", tile.target.empty() ? tile.executable : tile.target);
        return;
    }
    HandleDrawerAction(id);
}

void AppDrawer::Context(int id) {
    CommitName();
    if (id < kTiles) return;
    const auto& list = Current();
    size_t index = size_t(id - kTiles);
    if (index >= list.size()) return;
    const StartTile tile = list[index];
    TileMenuContext where{L"apps-layout.json", &view, openFolder, true};
    where.hidden = [this](const std::wstring& key) { return IsHidden(key); };
    where.name = [this](const StartTile& other) { return NameOf(other); };
    TileMenuResult result = RunTileMenu(where, tile);
    if (result.kind == TileMenuResult::None) return;
    ReloadTiles();
    if (result.kind == TileMenuResult::Rename) {
        OpenFolder(result.folder);
        EditName();
    }
}

}  // namespace otb
