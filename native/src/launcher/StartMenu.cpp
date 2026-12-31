#include "dock/Dock.h"
#include "gfx/Colours.h"
#include "launcher/StartMenu.h"
#include "system/WindowsUpdate.h"
#include "ui/Style.h"
#include "ui/Loc.h"

#define SECURITY_WIN32
#include <security.h>
#include <powrprof.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "launcher/FolderMenu.h"
#include "launcher/FolderIcon.h"
#include "settings/PrefSpecs.h"
#include "shell/AppWindows.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "ui/GlassMenu.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"

namespace otb {

using draw::Inset;
using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

namespace {

// DIPs, from the C# StartWindow (Width 940, root margin 24 23 24 16, phone column 278).
constexpr float kWidth = 940, kMinHeight = 620, kRadius = 32;
constexpr float kTop = 23, kBottomMargin = 16;
constexpr float kSearchHeight = 44, kSearchGap = 22, kFooterHeight = 52, kFooterGap = 14;
constexpr float kHeading = 34, kGridGap = 7, kTileHeight = 91, kRecentRow = 59, kRecentHeadingTop = 14, kRecentHeadingGap = 9;
constexpr float kPagination = 28;
constexpr int kColumns = 6, kPerPage = 18, kRecentShown = 8;
constexpr UINT kRecentMessage = WM_APP + 51;

const wchar_t* kPhoneRoutes[] = {L"messages", L"calling", L"photos", L"filetransfer"};

}  // namespace

StartMenu::StartMenu() : AdaptiveLauncher(L"One TaskBar · start menu", kRadius) {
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
    dragging.turnPage = [this](int delta) {
        Json settings;
        data::Load(L"settings.json", settings);
        if (!prefs::kDragTurnsPages.Read(settings)) return false;
        int pages = int(Current().size() + kPerPage - 1) / kPerPage;
        int next = std::clamp(page + delta, 0, std::max(0, pages - 1));
        if (next == page) return false;
        page = next;
        Render();
        return true;
    };
    drag.Bind(surface.Handle(), std::move(dragging));
    folderName.redraw = [this] {
        if (surface.Visible()) Render();
    };
    folderName.rename = [this](const std::wstring& folder, const std::wstring& name) {
        if (data::RenameFolder(L"start-pins.json", folder, name)) ReloadTiles();
    };
}

void StartMenu::Warm() {
    float scale = surface.Scale();
    std::vector<std::pair<std::wstring, int>> wanted;
    int slots = 0;
    for (const auto& tile : LoadStartTiles()) {
        if (++slots > kPerPage)
            break;
        if (!tile.Folder()) {
            wanted.emplace_back(tile.IconSource(), int(40 * scale + .5f));
            continue;
        }
        const bool category = tile.key.rfind(L"folder:auto:", 0) == 0;
        const size_t shown = std::min(tile.children.size(), size_t(category ? 9 : 4));
        for (size_t i = 0; i < shown; ++i)
            wanted.emplace_back(tile.children[i].IconSource(), int((category ? 10 : 13) * scale + .5f));
    }
    Icons::Prefetch(wanted);
}

void StartMenu::Load() {
    EndLayout();
    StartPlayback();
    if (!resuming) LoadHome();
    documents.Refresh(surface.Handle(), kRecentMessage);
    phoneEnabled = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["StartPhonePanel"].Bool(true);
    if (phoneEnabled) {
        phone = ReadPhone();
    } else {
        phone = PhoneSnapshot{};
        ClearPhone();
    }
    phoneImage = {};
    searchField.Reset(surface.Handle());
}

void StartMenu::ReturnFrom(LauncherPanel& page) {
    resuming = true;
    if (style::Animations()) {
        OpenReplacing(page);
    } else {
        // The media state is shared while the page still holds it: Start opens with its media column at once.
        Open();
        page.HideNow();
    }
    resuming = false;
}

void StartMenu::LoadHome() {
    tiles = LoadStartTiles();
    names.clear();
    auto catalog = LoadCatalogNames();
    std::function<void(const std::vector<StartTile>&)> resolve = [&](const std::vector<StartTile>& list) {
        for (const auto& tile : list) {
            if (tile.Folder()) {
                resolve(tile.children);
                continue;
            }
            // The C# menu shows the catalog's name (apps.json) and the stored one for an app the catalog misses.
            std::wstring known = CatalogName(catalog, tile);
            if (known != tile.name) names[tile.key] = known;
        }
    };
    resolve(tiles);
    // The last list stays until the new one is read: the menu opens at its full height and holds what it shows.
    moreRecent = false;
    openFolder.clear();
    folderName.Show(L"", L"");
    page = 0;
}

bool StartMenu::ProbeFolder(bool edit) {
    for (const auto& tile : tiles)
        if (tile.Folder()) {
            OpenFolder(tile.key);
            if (edit) EditName();
            return true;
        }
    return false;
}

void StartMenu::OpenFolder(const std::wstring& key) {
    openFolder = key;
    std::wstring title;
    for (const auto& tile : tiles)
        if (tile.key == key) title = tile.name;
    folderName.Show(key, title);
    page = 0;
    ResetPresses();
    Refit();
}

void StartMenu::CommitName() {
    if (!folderName.Focused()) return;
    folderName.Commit(surface.Handle());
    if (surface.Visible()) {
        searchField.Focus(surface.Handle());
        Render();
    }
}

void StartMenu::EditName() {
    searchField.Unfocus(surface.Handle());
    folderName.Edit(surface.Handle());
}

void StartMenu::AppsChanged() {
    if (surface.Visible()) ReloadTiles();
}

void StartMenu::ReloadTiles() {
    // The pins are read again; the open folder stays open while it still has apps.
    std::wstring folder = openFolder, kept;
    tiles = LoadStartTiles();
    for (const auto& tile : tiles)
        if (tile.Folder() && tile.key == folder) kept = folder;
    int shownPage = kept == folder ? page : 0;
    OpenFolder(kept);
    int pages = int(Current().size() + kPerPage - 1) / kPerPage;
    page = std::clamp(shownPage, 0, std::max(0, pages - 1));
    if (surface.Visible()) Refit();
}

const std::vector<StartTile>& StartMenu::Current() const {
    if (!openFolder.empty())
        for (const auto& tile : tiles)
            if (tile.Folder() && tile.key == openFolder) return tile.children;
    return tiles;
}

const std::wstring& StartMenu::NameOf(const StartTile& tile) const {
    auto found = names.find(tile.key);
    return found != names.end() ? found->second : tile.name;
}

D2D1_SIZE_F StartMenu::NaturalSize() {
    float wantedWidth = phoneEnabled ? kWidth : kWidth - sideWidth;
    const auto& list = Current();
    int shown = std::min<int>(kPerPage, int(list.size()));
    int rows = (std::max(0, shown) + kColumns - 1) / kColumns;
    float body = kHeading + kGridGap + rows * kTileHeight + (list.size() > size_t(kPerPage) ? kPagination : 0);
    // Nothing read yet (the first opening): room for a full list, so the menu does not grow a second time.
    const int listed = recent.empty() && documents.Loading() ? kRecentShown : int(recent.size());
    int recentRows = (std::min(kRecentShown, listed) + 1) / 2;
    if (!rows) body += 44;
    if (openFolder.empty()) {
        body += kRecentHeadingTop + kHeading + kRecentHeadingGap + std::max(1, recentRows) * kRecentRow + 3;
    }
    if (moreRecent) body = kRecentHeadingTop + kHeading + kRecentHeadingGap + std::min(7, (int(recent.size()) + 1) / 2) * kRecentRow;

    homeHeight = std::max(phoneEnabled ? kMinHeight : 300.f, std::ceil(kTop + kSearchHeight + kSearchGap + body + kFooterGap + kFooterHeight + kBottomMargin));
    FitPlayback(wantedWidth);
    if (mediaColumn) homeHeight = std::max(homeHeight, 502.f);
    return D2D1::SizeF(mainWidth + mediaColumn, homeHeight);
}

void StartMenu::DrawStartHeader(ID2D1DeviceContext*& context, bool& wide, float& right, float& y) {
    if (openFolder.empty() && !moreRecent) {
        y += kRecentHeadingTop;
        Label(context, L"최근 항목", 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(mainLeft + 8, y, right - 8, y + kHeading),
              material::Text(), false);
        std::wstring more = L"더 보기  ›";
        float pill = TextWidth(more, 11, DWRITE_FONT_WEIGHT_NORMAL) + 24;
        D2D1_RECT_F action = D2D1::RectF(right - 8 - pill, y + 1.5f, right - 8, y + 32.5f);
        // Enabled only with more than eight records; otherwise drawn at 45 %.
        int capacity = std::max(0, int((height - kBottomMargin - kFooterHeight - y - kHeading - kRecentHeadingGap) / kRecentRow)) * 2;
        int visible = std::min(kRecentShown, capacity);
        float enabled = recent.empty() ? .45f : 1.f;
        Press(context, kRecentMore, action, [&] {
            material::Card(context, action, 15.5f, enabled);
            Label(context, more, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, action, material::Text(enabled), false);
        }, 15.5f);
        y += kHeading + kRecentHeadingGap;
        float half = (right - mainLeft) / 2;
        for (int i = 0; i < int(recent.size()) && i < visible; ++i) {
            float x = mainLeft + (i % 2) * half, top = y + (i / 2) * kRecentRow;
            D2D1_RECT_F button = D2D1::RectF(x + 1, top + 1, x + half - 1, top + 57);
            Press(context, kRecent + i, button, [&] { DrawRecent(context, recent[i], button); });
        }
        if (recent.empty() && !documents.Loading())
            Label(context, L"Windows에서 기록한 최근 항목이 여기에 표시됩니다.", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(mainLeft + 9, y + 12, right - 9, y + 40), material::Muted(), true, true);
    }

    // The phone column (278 wide, 18 from the edges) when the menu is wide enough (830 DIP).
    if (wide) {
        if (phone.image && !phoneImage) {
            Com<IWICFormatConverter> converter;
            if (SUCCEEDED(Graphics::Instance().Wic()->CreateFormatConverter(converter.Put())) &&
                SUCCEEDED(converter->Initialize(phone.image.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                                WICBitmapPaletteTypeMedianCut)))
                context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, phoneImage.Put());
        }
        DrawPhone(context, SidePane(false));
    }
}

void StartMenu::DrawFolderBack(ID2D1DeviceContext*& context, float& right, float& y) {
    if (moreRecent) {
        DrawRecentPage(context, y, right);
    } else if (openFolder.empty()) {
        // "고정됨" with the "모든 앱  ›" pill (Paint.Action: 11 pt, 12 DIP sides, 31 high, the card face).
        Label(context, L"고정됨", 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(mainLeft + 8, y, right - 8, y + kHeading),
              material::Text(), false);
        std::wstring all = L"모든 앱  ›";
        float pill = TextWidth(all, 13, DWRITE_FONT_WEIGHT_NORMAL) + 24;
        D2D1_RECT_F action = D2D1::RectF(right - 8 - pill, y + 1.5f, right - 8, y + 32.5f);
        Press(context, kAllApps, action, [&] {
            material::Card(context, action, 15.5f);
            Label(context, all, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, action, material::Text(), false);
        }, 15.5f);
        y += kHeading;
    } else {
        // The folder heading: a 40 back key and the folder's name (18 pt semibold).
        D2D1_RECT_F back = D2D1::RectF(mainLeft, y, mainLeft + 40, y + 40);
        Press(context, kFolderBack, back, [&] { glyphs::Draw(context, "back", material::Text(), D2D1::Point2F(mainLeft + 20, y + 20), 20); });
        D2D1_RECT_F nameBox = D2D1::RectF(mainLeft + 46, y, right, y + 40);
        folderName.Draw(context, nameBox);
        Spot(kFolderName, nameBox);
        y += 40;
    }
}

void StartMenu::DrawUserFooter(ID2D1DeviceContext*& context, float& right) {
    // Footer: the user key (its glyph only; the owner asked for no name) on the left, four 40x40 tools on the right.
    float footer = height - kBottomMargin - kFooterHeight;
    D2D1_RECT_F user = D2D1::RectF(mainLeft, footer, mainLeft + 44, footer + kFooterHeight);
    Press(context, kUser, user, [&] {
        glyphs::Draw(context, "user", material::Text(), D2D1::Point2F(mainLeft + 12 + 10, footer + kFooterHeight / 2), 20);
    });
    static const char* tools[] = {"folder", "phone", "home", "power"};
    for (int i = 0; i < 4; ++i) {
        float x = right - 160 + i * 40;
        D2D1_RECT_F tool = D2D1::RectF(x, footer + 6, x + 40, footer + 46);
        Press(context, kTools + i, tool, [&] { glyphs::Draw(context, tools[i], material::Text(), D2D1::Point2F(x + 20, footer + kFooterHeight / 2), 20); });
    }
}

void StartMenu::DrawStartPage(ID2D1DeviceContext*& context, float& right, float& y, auto& list) {
    if (!moreRecent) y += kGridGap;
    float cell = (right - mainLeft) / kColumns;
    int first = page * kPerPage;
    int shown = std::min<int>(kPerPage, std::max(0, int(list.size()) - first));
    int shownRows = std::max(1, (shown + kColumns - 1) / kColumns);
    drag.Begin(L"start-pins.json", openFolder, D2D1::RectF(mainLeft, y, right, y + shownRows * kTileHeight),
               openFolder.empty() ? D2D1::RectF() : D2D1::RectF(mainLeft, y - kGridGap - 40, right, y - kGridGap));
    for (int i = first; i < int(list.size()) && i < first + kPerPage; ++i) {
        int slot = i - first;
        float x = mainLeft + (slot % kColumns) * cell, top = y + (slot / kColumns) * kTileHeight;
        D2D1_RECT_F button = D2D1::RectF(x + 1, top + 1, x + cell - 1, top + kTileHeight - 1);
        drag.Slot(list[i].key, list[i].Folder(), button);
        drag.Draw(context, list[i].key, [&] { Press(context, kTiles + i, button, [&] { DrawTile(context, list[i], button); }); });
    }
    if (list.empty() && !moreRecent)
        Label(context, L"앱을 우클릭해 시작 화면에 고정해 보세요.", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(mainLeft, y, right, y + 40), material::Muted(), true, true);
    if (list.empty() && !moreRecent) y += 44;
    y += ((std::max(0, shown) + kColumns - 1) / kColumns) * kTileHeight;
    if (list.size() > size_t(kPerPage)) {
        int pages = int(list.size() + kPerPage - 1) / kPerPage;
        Label(context, std::to_wstring(page + 1) + L" / " + std::to_wstring(pages), 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
              D2D1::RectF(mainLeft, y, right, y + kPagination), material::Muted(), false);
        y += kPagination;
    }
}

void StartMenu::Content(ID2D1DeviceContext* context) {
    // Slide the player in from the left. Search, drag slots, folder names,
    // recent rows and the footer all share the same moving left edge.
    const float inset = std::max(0.f, width - mainWidth);
    mainLeft = 24 + inset;
    bool wide = phoneEnabled && width - inset >= (mediaColumn ? 740.f : 830.f);
    float right = width - (wide ? sideWidth : 0) - 24;
    if (mediaColumn && inset > 0) DrawPlayback(context, SidePane(true));

    // The search field (LauncherSearchField with the keyboard in it).
    D2D1_RECT_F field = D2D1::RectF(mainLeft, kTop, right, kTop + kSearchHeight);
    if (BarCarried()) searchField.drawn = field;
    else searchField.Draw(context, field, Arrived());
    Spot(kSearch, field);

    float y = kTop + kSearchHeight + kSearchGap;
    const std::vector<StartTile> none;
    const auto& list = moreRecent ? none : Current();
    DrawFolderBack(context, right, y);
    DrawStartPage(context, right, y, list);
    DrawStartHeader(context, wide, right, y);

    DrawUserFooter(context, right);
}

void StartMenu::DrawTile(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& button) {
    // Tile: padding 4 5, icon 40 with 2 above and 7 below, the name at 11 pt, centred, two lines at most (30 DIP).
    float cx = (button.left + button.right) / 2;
    D2D1_RECT_F icon = D2D1::RectF(cx - 20, button.top + 7, cx + 20, button.top + 47);
    if (tile.Folder()) {
        DrawFolderIcon(context, tile, icon, surface.Scale(), surface.Handle());
    } else if (auto* bitmap = Icons::Tile(context, tile, int(40 * surface.Scale() + .5f), surface.Handle())) {
        context->DrawBitmap(bitmap, icon, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    Label(context, NameOf(tile), 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
          D2D1::RectF(button.left + 4, icon.bottom + 7, button.right - 4, icon.bottom + 37), material::Text(), true, true);
}

void StartMenu::ShowRecent(bool value) {
    moreRecent = value;
    recentRow = 0;
    ResetPresses();
    Refit();
}

void StartMenu::DrawRecentPage(ID2D1DeviceContext* context, float top, float right) {
    float y = top + kRecentHeadingTop;
    Label(context, L"최근 항목", 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(mainLeft + 8, y, right - 8, y + kHeading), material::Text(), false);
    std::wstring back = L"‹  뒤로";
    float pill = TextWidth(back, 11, DWRITE_FONT_WEIGHT_NORMAL) + 24;
    D2D1_RECT_F action = D2D1::RectF(right - 8 - pill, y + 1.5f, right - 8, y + 32.5f);
    Press(context, kRecentMore, action, [&] {
        material::Card(context, action, 15.5f);
        Label(context, back, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, action, material::Text(), false);
    });
    y += kHeading + kRecentHeadingGap;
    // Whole rows down to the footer; the wheel moves by a row.
    float bottom = height - kBottomMargin - kFooterHeight - kFooterGap;
    recentRows = std::max(1, int((bottom - y) / kRecentRow));
    float half = (right - mainLeft) / 2;
    for (int i = recentRow * 2; i < int(recent.size()) && i < (recentRow + recentRows) * 2; ++i) {
        float x = mainLeft + (i % 2) * half, itemTop = y + (i / 2 - recentRow) * kRecentRow;
        D2D1_RECT_F button = D2D1::RectF(x + 1, itemTop + 1, x + half - 1, itemTop + 57);
        Press(context, kRecent + i, button, [&] { DrawRecent(context, recent[i], button); });
    }
    if (recent.empty())
        Label(context, L"Windows에서 기록한 최근 항목이 여기에 표시됩니다.", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(mainLeft + 9, y + 12, right - 9, y + 40), material::Muted(), true, true);
}

void StartMenu::DrawRecent(ID2D1DeviceContext* context, const RecentItem& item, const D2D1_RECT_F& button) {
    // Row: padding 9; a 48x36 thumbnail (radius 6) or the file's icon at 30 in a 58 column; the name at 12 pt and
    // "최근 열람 · M월 d일  H:mm" at 10 pt below it.
    D2D1_RECT_F inner = Inset(button, 9, 9);
    float cy = (inner.top + inner.bottom) / 2;
    D2D1_RECT_F thumb = D2D1::RectF(inner.left, cy - 18, inner.left + 48, cy + 18);
    float scale = surface.Scale();
    if (auto* picture = Icons::Thumbnail(context, item.path, 128, surface.Handle())) {
        draw::Cover(context, picture, thumb, 6);
    } else {
        auto* icon = Icons::Get(context, item.path, int(30 * scale + .5f), L"", true, surface.Handle());
        if (!icon) icon = Icons::Stock(context, true);
        if (!icon) glyphs::Draw(context, "folder", material::Text(), D2D1::Point2F(thumb.left + 15, cy), 24);
        if (icon) context->DrawBitmap(icon, D2D1::RectF(thumb.left, cy - 15, thumb.left + 30, cy + 15), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    FILETIME local;
    SYSTEMTIME when{};
    FileTimeToLocalFileTime(&item.time, &local);
    FileTimeToSystemTime(&local, &when);
    wchar_t stamp[64];
    swprintf(stamp, ARRAYSIZE(stamp), L"%ls · %ls  %d:%02d", loc::T(L"최근 열람").c_str(), loc::Date(when, L"M월 d일").c_str(), when.wHour,
                 when.wMinute);
    float textLeft = inner.left + 58;
    Label(context, item.name, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(textLeft, cy - 17, inner.right, cy + 1), material::Text(), false);
    Label(context, stamp, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(textLeft, cy + 1, inner.right, cy + 16), material::Muted(), false);
}

void StartMenu::DrawPhoneBody(ID2D1DeviceContext*& context, D2D1_RECT_F& inner, float& width) {
    // Footer, from the bottom: the open button (38 high, #18FFFFFF with the rim, 12 pt, left aligned), above it the
    // last-received line (10 pt, 5 in, 8 above the button).
    D2D1_RECT_F open = D2D1::RectF(inner.left, inner.bottom - 38, inner.right, inner.bottom);
    std::wstring openText = phone.available ? L"휴대폰과 연결 열기  ›" : L"휴대폰 연결하기  ›";
    Press(context, kPhoneOpen, open, [&] {
        Com<ID2D1SolidColorBrush> fill;
        context->CreateSolidColorBrush(material::Wash(0x18 / 255.f), fill.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(open, 19, 19), fill.Get());
        material::Rim(context, open, 19);
        Label(context, openText, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(open.left + 12, open.top, open.right - 12, open.bottom),
              material::Text(), false);
    }, 19);
    std::wstring updated = L"연결 후 기기 상태와 바로가기가 표시됩니다.";
    if (phone.available) {
        FILETIME local;
        SYSTEMTIME when{};
        FileTimeToLocalFileTime(&phone.updated, &local);
        FileTimeToSystemTime(&local, &when);
        wchar_t stamp[96];
        swprintf(stamp, ARRAYSIZE(stamp), L"%ls · %d-%d %d:%02d", loc::T(L"최근 수신").c_str(), when.wMonth, when.wDay, when.wHour, when.wMinute);
        updated = stamp;
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER a, b;
        a.LowPart = now.dwLowDateTime;
        a.HighPart = now.dwHighDateTime;
        b.LowPart = phone.updated.dwLowDateTime;
        b.HighPart = phone.updated.dwHighDateTime;
        if (a.QuadPart > b.QuadPart && (a.QuadPart - b.QuadPart) / 10000000ull > 180) updated += L"\n휴대폰과 연결에서 갱신할 수 있습니다.";
    }
    float updatedHeight = TextHeight(updated, 10, DWRITE_FONT_WEIGHT_NORMAL, width - 5, 200);
    float footerTop = open.top - 8 - updatedHeight;
    Label(context, updated, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(inner.left + 5, footerTop, inner.right, open.top - 8),
          material::Muted(), true, true);
    context->PushAxisAlignedClip(D2D1::RectF(inner.left - 4, inner.top + 30, inner.right + 4, footerTop - 10), D2D1_ANTIALIAS_MODE_ALIASED);
}

void StartMenu::DrawPhoneStatus(ID2D1DeviceContext*& context, D2D1_RECT_F& inner, float& centerX, float& y) {
    // State row, centred: connection (14), Bluetooth (15), battery icon (17) and level (12 pt).
    if (phone.available) {
        float batteryText = phone.battery.empty() ? 0 : TextWidth(phone.battery, 12, DWRITE_FONT_WEIGHT_NORMAL);
        float row = 14 + 12 + (phone.bluetooth >= 0 ? 15 + 12 : 0) + (phone.battery.empty() ? 0 : 17 + 5 + batteryText);
        float x = centerX - row / 2, mid = y + 9;
        D2D1_COLOR_F linked = phone.connected == 1 ? D2D1::ColorF(colour::kPhoneLinked) : material::Muted();
        glyphs::Draw(context, "network", linked, D2D1::Point2F(x + 7, mid), 14);
        x += 14 + 12;
        if (phone.bluetooth >= 0) {
            glyphs::Draw(context, "bluetooth", material::Text(phone.bluetooth == 1 ? 1.f : .4f), D2D1::Point2F(x + 7.5f, mid), 15);
            x += 15 + 12;
        }
        if (!phone.battery.empty()) {
            glyphs::Draw(context, phone.charging == 1 ? "battery" : "battery-plain", material::Text(), D2D1::Point2F(x + 8.5f, mid), 17);
            x += 17 + 5;
            Label(context, phone.battery, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, mid - 9, x + batteryText + 2, mid + 9),
                  material::Text(), false);
        }
        y += 18;
    }
    // Shortcuts (22 below): 43-high rows, 3 apart, with a 20 glyph 14 from the 13 pt label.
    y += 22;
    static const char* glyphNames[] = {"message", "call", "photo", "send"};
    static const wchar_t* labels[] = {L"메시지", L"통화", L"사진", L"파일 보내기"};
    for (int i = 0; i < 4; ++i) {
        float top = y;
        D2D1_RECT_F row = D2D1::RectF(inner.left, top, inner.right, top + 43);
        Press(context, kPhoneShortcut + i, row, [&] {
            glyphs::Draw(context, glyphNames[i], material::Text(), D2D1::Point2F(inner.left + 12 + 10, top + 21.5f), 20);
            Label(context, labels[i], 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(inner.left + 12 + 20 + 14, top, inner.right, top + 43),
                  material::Text(), false);
        });
        y += 46;
    }
}

void StartMenu::DrawPhoneFrame(ID2D1DeviceContext*& context, float& centerX, float& y) {
    if (phoneImage) {
        // A 52x108 frame (radius 9, #101713 with a 1.5 #65FFFFFF edge) around the 46x100 picture.
        D2D1_RECT_F frame = D2D1::RectF(centerX - 26, y, centerX + 26, y + 108);
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kPhoneGround), brush.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(frame, 9, 9), brush.Get());
        draw::Cover(context, phoneImage.Get(), D2D1::RectF(centerX - 23, y + 4, centerX + 23, y + 104), 6);
        brush->SetColor(material::Wash(0x65 / 255.f));
        context->DrawRoundedRectangle(D2D1::RoundedRect(Inset(frame, .75f, .75f), 8.25f, 8.25f), brush.Get(), 1.5f);
    } else {
        glyphs::Draw(context, "phone", material::Text(), D2D1::Point2F(centerX, y + 54), 76);
    }
}

void StartMenu::DrawPhone(ID2D1DeviceContext* context, const D2D1_RECT_F& pane) {
    // PhonePane: radius 27, the card film (no rim), padding 16 15.
    material::Film(context, pane, sideRadius);
    D2D1_RECT_F inner = D2D1::RectF(pane.left + 16, pane.top + 15, pane.right - 16, pane.bottom - 15);
    float w = inner.right - inner.left, cx = (inner.left + inner.right) / 2;
    // Heading: "Windows와 연결" (14 semibold) and a 29x29 reload key.
    Label(context, L"Windows와 연결", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
          D2D1::RectF(inner.left, inner.top, inner.right - 30, inner.top + 30), material::Text(), false);
    D2D1_RECT_F reload = D2D1::RectF(inner.right - 29, inner.top + .5f, inner.right, inner.top + 29.5f);
    Press(context, kPhoneReload, reload, [&] {
        glyphs::Draw(context, "rotation", material::Text(), D2D1::Point2F((reload.left + reload.right) / 2, (reload.top + reload.bottom) / 2), 15);
    });
    DrawPhoneBody(context, inner, w);

    // Body: the phone (108 high, 18 above, 12 below), name, status, state icons, shortcuts, phone screen.
    float y = inner.top + 30 + 18;
    DrawPhoneFrame(context, cx, y);
    y += 108 + 12;
    float nameHeight = TextHeight(phone.name, 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, w, 62);
    Label(context, phone.name, 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(inner.left, y, inner.right, y + nameHeight + 1),
          material::Text(), true, true);
    y += nameHeight + 9;
    float statusHeight = TextHeight(phone.status, 12, DWRITE_FONT_WEIGHT_NORMAL, w, 400);
    Label(context, phone.status, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(inner.left, y, inner.right, y + statusHeight + 1),
          material::Muted(), true, true);
    y += statusHeight + 8;
    DrawPhoneStatus(context, inner, cx, y);
    if (phone.actions.count(L"screen")) {
        // "휴대폰 화면  ›": 35 high, transparent with the rim, 12 pt, left aligned.
        D2D1_RECT_F screen = D2D1::RectF(inner.left, y, inner.right, y + 35);
        Press(context, kPhoneScreen, screen, [&] {
            material::Rim(context, screen, 17.5f);
            Label(context, L"휴대폰 화면  ›", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(screen.left + 12, screen.top, screen.right - 12, screen.bottom), material::Text(), false);
        }, 17.5f);
    }
    context->PopAxisAlignedClip();
}

bool StartMenu::Enabled(int id) const {
    if (id >= Output && id <= Art) return player.Enabled(id, track);
    if (id >= kPhoneShortcut && id < kPhoneShortcut + 4) return phone.actions.count(kPhoneRoutes[id - kPhoneShortcut]) > 0;
    if (id == kRecentMore) return moreRecent || !recent.empty();
    return true;
}

bool StartMenu::Back() {
    if (drag.Cancel()) return true;
    if (moreRecent) {
        ShowRecent(false);
        return true;
    }
    if (openFolder.empty()) return false;
    CommitName();
    OpenFolder(L"");
    return true;
}

void StartMenu::Wheel(int delta) {
    if (moreRecent) {
        if (drag.Dragging()) return;
        int rows = int(recent.size() + 1) / 2;
        int first = std::clamp(recentRow + (delta < 0 ? 1 : -1), 0, std::max(0, rows - recentRows));
        if (first == recentRow) return;
        recentRow = first;
        Render();
        return;
    }
    if (drag.Dragging()) {
        Json settings;
        data::Load(L"settings.json", settings);
        if (!prefs::kDragTurnsPages.Read(settings)) return;
    }
    // Pages of pins, like the C# pager arrows (also works while dragging a tile across pages).
    int pages = int(Current().size() + kPerPage - 1) / kPerPage;
    int next = std::clamp(page + (delta < 0 ? 1 : -1), 0, std::max(0, pages - 1));
    if (next == page) return;
    page = next;
    Render();
    if (drag.Dragging()) drag.Refresh();
}

bool StartMenu::Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == WM_SHOWWINDOW && !w) phoneImage = {};
    if (PlaybackMessage(message, w)) return true;
    if (message == WM_CAPTURECHANGED) drag.Cancel();
    if (message == kRecentMessage) {
        if (documents.Take(recent) && Visible())
            Refit();
        return true;
    }
    if (folderName.Message(surface.Handle(), message, w, l, result)) {
        // Enter ends the naming: the keyboard goes back to the search field.
        if (message == WM_KEYDOWN && w == VK_RETURN) searchField.Focus(surface.Handle());
        return true;
    }
    return searchField.Message(surface.Handle(), message, w, l, result);
}

void StartMenu::PowerMenu() {
    // The C# power menu: lock, sleep, shut down, restart (+ update shutdown/restart when pending).
    POINT at;
    GetCursorPos(&at);
    std::vector<GlassMenuItem> items = {{1, L"잠금", "lock"}, {2, L"절전", "moon"}};
    if (winupdate::RestartPending()) {
        items.push_back({});
        items.push_back({6, loc::T(L"업데이트 후 종료"), "windows-update"});
        items.push_back({7, loc::T(L"업데이트 후 다시 시작"), "windows-update"});
        items.push_back({});
    }
    items.push_back({3, L"전원 끄기", "power"});
    items.push_back({4, L"다시 시작", "rotation"});
    int choice = glass_menu::Run(items, at);
    if (!choice) return;
    Close();
    if (choice == 1) {
        LockWorkStation();
    } else if (choice == 2) {
        SetSuspendState(FALSE, FALSE, FALSE);
    } else if (choice == 6) {
        winupdate::ShutdownWithUpdate();
    } else if (choice == 7) {
        winupdate::RestartWithUpdate();
    } else {
        HANDLE token;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
            TOKEN_PRIVILEGES privileges{};
            privileges.PrivilegeCount = 1;
            LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid);
            privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
            CloseHandle(token);
        }
        ExitWindowsEx(choice == 3 ? EWX_SHUTDOWN | EWX_POWEROFF : EWX_REBOOT, SHTDN_REASON_FLAG_PLANNED);
    }
}

bool StartMenu::SelectStartTile(int& id) {
    if (!phoneEnabled && id >= kPhoneReload && id <= kPhoneOpen)
        return true;
    if (id == kRecentMore) {
        CommitName();
        ShowRecent(!moreRecent);
        return true;
    }
    if (id == kFolderName) {
        EditName();
        return true;
    }
    CommitName();
    const auto& list = Current();
    if (id >= kTiles && id < kRecent) {
        int index = id - kTiles;
        if (index >= int(list.size())) return true;
        const StartTile tile = list[index];
        if (tile.Folder()) {
            OpenFolder(tile.key);
            return true;
        }
        Close();
        LaunchApp(AppsFolderId(tile.appId) ? tile.appId : L"", tile.target.empty() ? tile.executable : tile.target);
        return true;
    }
    if (id >= kRecent) {
        int index = id - kRecent;
        if (index >= int(recent.size())) return true;
        std::wstring path = recent[index].path;
        Close();
        shell::Open(path);
        return true;
    }
    return false;
}

void StartMenu::FindPhoneRoute(int& id) {
    auto found = phone.actions.find(kPhoneRoutes[id - kPhoneShortcut]);
    if (found == phone.actions.end()) return;
    std::wstring uri = found->second;
    Close();
    shell::Open(uri);
    return;
}

void StartMenu::ActivatePhoneScreen(int& id) {
    auto found = phone.actions.find(id == kPhoneScreen ? L"screen" : L"open");
    std::wstring uri = found != phone.actions.end() ? found->second : std::wstring(L"ms-settings:mobile-devices-addphone-direct");
    Close();
    shell::Open(uri);
    return;
}

bool StartMenu::HandleStartNavigation(int& id) {
    switch (id) {
    case kSearch:
        if (search) {
            search(L"");
        } else {
            Close();
            shell::WindowsKey('S');
        }
        break;
    case kAllApps:
        if (allApps) allApps();
        break;
    case kFolderBack:
        Back();
        break;
    case kUser:
        Close();
        shell::Open(shell::KnownFolder(FOLDERID_Profile));
        break;
    case kTools:
        Close();
        shell::Open(shell::KnownFolder(FOLDERID_Documents));
        break;
    case kTools + 1:
        Close();
        shell::Open(L"ms-settings:mobile-devices-addphone-direct");
        break;
    default: return false;
    }
    return true;
}

void StartMenu::Pressed(int id) {
    if (PlaybackCommand(id)) return;
    if (SelectStartTile(id)) return;
    if (id >= kPhoneShortcut && id < kPhoneShortcut + 4) {
        return FindPhoneRoute(id);
    }
    if (!HandleStartNavigation(id)) {
        switch (id) {
        case kTools + 2:
            if (settings) {
                Close();
                settings();
            }
            break;
        case kTools + 3:
            PowerMenu();
            break;
        case kPhoneReload:
            phone = ReadPhone(true);
            phoneImage = {};
            Render();
            break;
        case kPhoneScreen:
        case kPhoneOpen: {
            ActivatePhoneScreen(id);
            break;
        }
        default:
            break;
        }
    }
}

void StartMenu::Context(int id) {
    CommitName();
    if (id < kTiles || id >= kRecent) return;
    const auto& list = Current();
    size_t index = size_t(id - kTiles);
    if (index >= list.size()) return;
    const StartTile tile = list[index];
    TileMenuContext where{L"start-pins.json", &tiles, openFolder};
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
