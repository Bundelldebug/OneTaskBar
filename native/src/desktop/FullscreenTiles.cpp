#include "desktop/FullscreenTiles.h"
#include "gfx/Colours.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>

#include "launcher/QuickToggles.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {
namespace {
constexpr UINT_PTR kHold = 302;
constexpr float kStride = WidgetTile::kCell + WidgetTile::kGap;
bool Inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
void Round(ID2D1DeviceContext* c, D2D1_RECT_F r, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> b;
    c->CreateSolidColorBrush(color, b.Put());
    if (b)
        c->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), b.Get());
}
const D2D1_COLOR_F kWhite = D2D1::ColorF(colour::kWhite);
const D2D1_COLOR_F kPanel = colour::Of(colour::kCornerPanel, .95f);
std::vector<std::wstring> List(const Json& value) {
    std::vector<std::wstring> result;
    for (const auto& item : value.Items())
        result.push_back(item.String());
    return result;
}
const FullscreenFamily* Family(const std::wstring& token) {
    std::wstring key = token.substr(0, token.find(L':'));
    for (const auto& family : FullscreenFamilies())
        if (key == family.key)
            return &family;
    return nullptr;
}
bool Parse(const std::wstring& token, WidgetTile& tile) {
    const auto* family = Family(token);
    size_t colon = token.find(L':');
    if (!family || colon == std::wstring::npos)
        return false;
    std::wstring span = token.substr(colon + 1);
    if (std::find(family->spans.begin(), family->spans.end(), span) == family->spans.end())
        return false;
    tile.family = family->key;
    tile.columns = span[0] - L'0';
    tile.rows = span[2] - L'0';
    return tile.Known();
}
}  // namespace

const std::vector<FullscreenFamily>& FullscreenFamilies() {
    static const std::vector<FullscreenFamily> families{
        {L"weather", L"날씨", {L"2x2", L"2x1", L"1x1"}}, {L"moon", L"달의 위상", {L"1x1"}},
        {L"rain", L"강수 확률", {L"1x1"}}, {L"gauges", L"배터리 상태(원형)", {L"2x1", L"2x2", L"4x1"}},
        {L"power-list", L"배터리 상태(목록형)", {L"2x2", L"4x2"}}, {L"calendar", L"달력", {L"2x2"}},
        {L"todo", L"리마인더", {L"2x1", L"2x2", L"4x2"}},
        {L"clock-digital", L"디지털 시계", {L"2x1", L"2x2", L"4x1", L"4x2", L"1x1"}},
        {L"clock-analog", L"아날로그 시계", {L"2x1", L"2x2", L"1x1"}},
        {L"clock-dual", L"듀얼 시계", {L"2x1", L"2x2", L"4x1", L"4x2"}},
        {L"player", L"플레이어", {L"2x2", L"4x1"}}, {L"care", L"디바이스 케어", {L"2x1", L"2x2", L"4x1", L"4x2"}},
        {L"search", L"검색", {L"2x1", L"4x1"}}};
    return families;
}

void FullscreenTiles::FindFreeCells(auto& columns, auto& rows, auto& used, auto& result, size_t& index, float& best, int& c) {
    for (int r = 0; r + rows[index] <= 2; ++r) {
        float rank = c + r * 1.5f;
        unsigned mask = ((1u << rows[index]) - 1) << r;
        bool free = true;
        for (int x = c; x < c + columns[index]; ++x)
            free = free && !(used[size_t(x)] & mask);
        if (!free || rank >= best)
            continue;
        best = rank;
        result[index] = {c, float(r)};
    }
}

std::vector<FullscreenTiles::Cell> FullscreenTiles::Place(const std::vector<int>& columns, const std::vector<int>& rows, int limit) {
    limit = std::clamp(limit, 0, 128);
    std::vector<unsigned> used(size_t(limit), 0);
    std::vector<Cell> result(columns.size());
    if (columns.size() != rows.size())
        return result;
    for (size_t i = 0; i < columns.size(); ++i) {
        if (columns[i] < 1 || rows[i] < 1 || rows[i] > 2)
            continue;
        float best = 1e9f;
        for (int c = 0; c + columns[i] <= limit; ++c) {
            FindFreeCells(columns, rows, used, result, i, best, c);
        }
        if (result[i].column < 0)
            continue;
        unsigned mask = ((1u << rows[i]) - 1) << int(result[i].row);
        for (int c = result[i].column; c < result[i].column + columns[i]; ++c)
            used[size_t(c)] |= mask;
    }
    for (size_t i = 0; i < columns.size(); ++i) {
        if (result[i].column < 0 || rows[i] != 1)
            continue;
        unsigned other = 1u << (1 - int(result[i].row));
        bool alone = true;
        for (int c = result[i].column; c < result[i].column + columns[i]; ++c)
            alone = alone && !(used[size_t(c)] & other);
        if (alone)
            result[i].row = .5f;
    }
    return result;
}

void FullscreenTiles::Load(HWND window) {
    host = window;
    Sync(Json::ReadFile(LegacyDataFolder() + L"\\settings.json"));
}

void FullscreenTiles::Sync(const Json& settings) {
    CancelPress();
    savedTiles = settings.Has("FullscreenTiles") ? List(settings["FullscreenTiles"]) :
        std::vector<std::wstring>{L"weather:2x2", L"moon:1x1", L"rain:1x1", L"gauges:2x1", L"calendar:2x2", L"todo:2x2"};
    savedActions = settings.Has("FullscreenActions") ? List(settings["FullscreenActions"]) : std::vector<std::wstring>{L"capture", L"mute"};
    enabled = settings["FullscreenWidgets"].Bool(true);
    entries.clear();
    bool weather = Weather::Instance().Configured();
    for (const auto& token : savedTiles) {
        Entry entry;
        entry.token = token;
        if (!Parse(token, entry.tile))
            continue;
        if (!weather && (entry.tile.family == L"weather" || entry.tile.family == L"rain"))
            continue;
        entry.tile.host = host;
        entry.tile.action = [this](int id) {
            if (tileAction)
                tileAction(id);
        };
        entries.push_back(std::move(entry));
    }
    for (const auto& key : savedActions) {
        if (!toggles::Find(key))
            continue;
        Entry entry;
        entry.token = key;
        entry.action = true;
        entry.tile.columns = entry.tile.rows = 1;
        entries.push_back(std::move(entry));
    }
    if (selected >= int(entries.size()))
        selected = -1;
}

void FullscreenTiles::Retire() {
    EndEdit();
    entries.clear();
    spots.clear();
    layer.Reset();
    host = nullptr;
}

void FullscreenTiles::DrawTileEntry(ID2D1DeviceContext*& context, auto& scheme, const SYSTEMTIME& now, auto& media,
    size_t& index, D2D1_RECT_F& box) {
    Entry& entry = entries[index];
    entry.box = box;
    entry.visible = true;
    if (dragging && int(index) == selected) {
        box.left += pointer.x - pressAt.x;
        box.right += pointer.x - pressAt.x;
        box.top += pointer.y - pressAt.y;
        box.bottom += pointer.y - pressAt.y;
    }
    float radius = (entry.action || entry.tile.Pill() ? 44.f : 28.f) * fit;
    Round(context, box, radius, scheme.surface);
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale(fit, fit) * D2D1::Matrix3x2F::Translation(box.left, box.top) * before);
    if (entry.action) {
        const auto* spec = toggles::Find(entry.token);
        glyphs::Draw(context, spec->icon, scheme.ink, D2D1::Point2F(44, 44), 28);
    } else {
        entry.tile.media = &media;
        entry.tile.Draw(context, scheme, now);
        entry.tile.media = nullptr;
    }
    context->SetTransform(before);
    spots.push_back({box, kEntry, int(index)});
    if (editing) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(kWhite, brush.Put());
        if (brush)
            context->DrawRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get(), selected == int(index) ? 2.5f : 1.f);
        D2D1_RECT_F badge = D2D1::RectF(box.left - 8, box.top - 8, box.left + 16, box.top + 16);
        Round(context, badge, 12, D2D1::ColorF(colour::kCloseRed));
        glyphs::Draw(context, "close", kWhite, D2D1::Point2F(box.left + 4, box.top + 4), 11);
        spots.push_back({badge, kRemove, int(index)});
    }
}

void FullscreenTiles::FitTileCells(ID2D1DeviceContext*& context, float& width, float& top, float& room, float& opacity,
    auto& scheme, const SYSTEMTIME& now, auto& media, auto& columns, auto& rows) {
    auto cells = Place(columns, rows, int(((width - 96) / fit + WidgetTile::kGap) / kStride));
    int occupied = 0;
    for (size_t i = 0; i < cells.size(); ++i)
        if (cells[i].column >= 0)
            occupied = std::max(occupied, cells[i].column + columns[i]);
    if (!occupied)
        return;
    float left = (width - WidgetTile::Span(occupied) * fit) / 2;
    if (!layer)
        context->CreateLayer(layer.Put());
    if (layer)
        context->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                      D2D1::IdentityMatrix(), opacity), layer.Get());
    const bool lifting = dragging && selected >= 0 && size_t(selected) < entries.size();
    for (size_t pass = 0; pass < cells.size() + size_t(lifting); ++pass) {
        if (lifting && pass == size_t(selected)) continue;
        size_t i = pass == cells.size() ? size_t(selected) : pass;
        if (cells[i].column < 0)
            continue;
        float x = left + cells[i].column * kStride * fit, y = top + cells[i].row * kStride * fit;
        D2D1_RECT_F box = D2D1::RectF(x, y, x + WidgetTile::Span(columns[i]) * fit, y + WidgetTile::Span(rows[i]) * fit);
        if (i == entries.size()) {
            Round(context, box, 44 * fit, scheme.surface);
            draw::Label(context, L"+", 34 * fit, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, box, scheme.ink, false);
            spots.push_back({box, kAdd});
            continue;
        }
        if (lifting && int(i) != selected && !entries[i].action &&
            pointer.x >= box.left && pointer.x <= box.right && pointer.y >= box.top && pointer.y <= box.bottom) {
            const float at = pointer.x < (box.left + box.right) / 2 ? box.left - 6 : box.right + 6;
            Round(context, D2D1::RectF(at-2, box.top+6, at+2, box.bottom-6), 2, D2D1::ColorF(colour::kTileBlue));
        }
        DrawTileEntry(context, scheme, now, media, i, box);
    }
    float bottom = top + WidgetTile::Span(2) * fit;
    if (editing)
        Editor(context, width, bottom);
    if (choosing)
        Chooser(context, width, top, top + room);
    if (layer)
        context->PopLayer();
}

void FullscreenTiles::Draw(ID2D1DeviceContext* context, float width, float top, float room, float opacity,
                           const TileScheme& scheme, const SYSTEMTIME& now, const MediaSession::State& media) {
    spots.clear();
    interactive = enabled && opacity > .9f;
    for (auto& entry : entries)
        entry.visible = false;
    if (!enabled || opacity <= .001f)
        return;
    fit = std::min(1.f, (room - (editing ? 64 : 0)) / WidgetTile::Span(2));
    if (fit < .6f)
        return;
    std::vector<int> columns, rows;
    for (const auto& entry : entries) {
        columns.push_back(entry.tile.columns);
        rows.push_back(entry.tile.rows);
    }
    if (editing) {
        columns.push_back(1);
        rows.push_back(1);
    }
    return FitTileCells(context, width, top, room, opacity, scheme, now, media, columns, rows);
}

void FullscreenTiles::Editor(ID2D1DeviceContext* c, float width, float bottom) {
    struct Key { std::wstring text; Role role; std::wstring value; float width; };
    std::vector<Key> keys;
    if (selected >= 0 && selected < int(entries.size()) && !entries[size_t(selected)].action) {
        const auto* family = Family(entries[size_t(selected)].token);
        for (const auto& span : family->spans)
            keys.push_back({span, kSize, span, 52});
        keys.push_back({L"←", kMove, L"-1", 38});
        keys.push_back({L"→", kMove, L"1", 38});
    }
    keys.push_back({L"위젯 추가", kAdd, L"", 94});
    keys.push_back({L"완료", kDone, L"", 60});
    float wide = 12;
    for (const auto& key : keys)
        wide += key.width;
    float x = std::max(12.f, (width - wide) / 2), y = bottom + 12;
    Round(c, D2D1::RectF(x, y, x + wide, y + 44), 22, kPanel);
    x += 6;
    for (const auto& key : keys) {
        D2D1_RECT_F box = D2D1::RectF(x, y + 6, x + key.width, y + 38);
        if (key.role == kSize && entries[size_t(selected)].token.ends_with(L":" + key.value))
            Round(c, box, 16, D2D1::ColorF(colour::kWhite, .25f));
        draw::Label(c, key.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, box, kWhite, false);
        spots.push_back({box, key.role, selected, key.value});
        x += key.width;
    }
}

void FullscreenTiles::AddTileChoice(auto& options) {
    for (const auto& key : toggles::Order()) {
        const auto* spec = toggles::Find(key);
        if (!spec || std::find(savedActions.begin(), savedActions.end(), key) != savedActions.end())
            continue;
        options.push_back({spec->title, key});
    }
}

void FullscreenTiles::Chooser(ID2D1DeviceContext* c, float width, float top, float bottom) {
    float wide = std::min(440.f, width - 24), tall = std::min(460.f, bottom - top), x = (width - wide) / 2, y = top;
    D2D1_RECT_F box = D2D1::RectF(x, y, x + wide, y + tall);
    Round(c, box, 28, kPanel);
    draw::Label(c, L"추가할 위젯", 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                D2D1::RectF(x + 18, y + 10, x + wide - 52, y + 50), kWhite, false);
    glyphs::Draw(c, "close", kWhite, D2D1::Point2F(x + wide - 28, y + 30), 16);
    spots.clear();
    spots.push_back({box, kChooseClose, -1, L"stay"});
    spots.push_back({D2D1::RectF(x + wide - 48, y + 10, x + wide - 8, y + 50), kChooseClose});
    struct Option { std::wstring text, token; };
    std::vector<Option> options;
    for (const auto& family : FullscreenFamilies()) {
        bool used = false;
        for (const auto& entry : entries)
            used = used || (!entry.action && entry.tile.family == family.key);
        if (used || ((!wcscmp(family.key, L"weather") || !wcscmp(family.key, L"rain")) && !Weather::Instance().Configured()))
            continue;
        auto span = std::find(family.spans.begin(), family.spans.end(), L"2x2");
        options.push_back({family.title, std::wstring(family.key) + L":" + (span == family.spans.end() ? family.spans.front() : *span)});
    }
    if (std::count_if(savedActions.begin(), savedActions.end(), [](const std::wstring& key) { return toggles::Find(key) != nullptr; }) < 2) {
        AddTileChoice(options);
    }
    D2D1_RECT_F list = D2D1::RectF(x + 14, y + 54, x + wide - 14, y + tall - 14);
    pickerScroll = std::clamp(pickerScroll, 0.f, std::max(0.f, float((options.size() + 1) / 2) * 42 - (list.bottom - list.top)));
    c->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float column = (wide - 28) / 2;
    for (size_t i = 0; i < options.size(); ++i) {
        float l = list.left + (i % 2) * column, t = list.top + (i / 2) * 42 - pickerScroll;
        D2D1_RECT_F key = D2D1::RectF(l + 2, t + 2, l + column - 2, t + 40);
        draw::Label(c, options[i].text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, draw::Inset(key, 10, 0), kWhite, false);
        key.top = std::max(key.top, list.top);
        key.bottom = std::min(key.bottom, list.bottom);
        if (key.bottom > key.top)
            spots.push_back({key, kChoose, -1, options[i].token});
    }
    c->PopAxisAlignedClip();
}

int FullscreenTiles::Hit(float x, float y) const {
    for (int i = int(spots.size()) - 1; i >= 0; --i)
        if (Inside(spots[size_t(i)].box, x, y))
            return i;
    return -1;
}

void FullscreenTiles::Save(const std::vector<std::wstring>& tokens, bool actions) {
    // Edit only this list. Unknown tokens and weather hidden for lack of a location keep their saved slots.
    bool saved = data::EditPreferences([&](Json& settings) {
        Json array = Json::Array();
        for (const auto& token : tokens)
            array.Push(Json::Of(token));
        settings.Set(actions ? "FullscreenActions" : "FullscreenTiles", std::move(array));
    });
    if (saved)
        Sync(Json::ReadFile(LegacyDataFolder() + L"\\settings.json"));
}

void FullscreenTiles::Remove(int index) {
    if (index < 0 || index >= int(entries.size()))
        return;
    Entry& entry = entries[size_t(index)];
    auto list = entry.action ? savedActions : savedTiles;
    auto at = std::find(list.begin(), list.end(), entry.token);
    if (at != list.end())
        list.erase(at);
    Save(list, entry.action);
    selected = -1;
}

void FullscreenTiles::Resize(int index, const std::wstring& span) {
    if (index < 0 || index >= int(entries.size()) || entries[size_t(index)].action)
        return;
    auto list = savedTiles;
    auto at = std::find(list.begin(), list.end(), entries[size_t(index)].token);
    if (at != list.end())
        *at = entries[size_t(index)].tile.family + L":" + span;
    Save(list, false);
}

void FullscreenTiles::Move(int index, int delta) {
    if (index < 0 || index >= int(entries.size()) || entries[size_t(index)].action)
        return;
    std::vector<std::wstring> shown;
    for (const auto& entry : entries)
        if (!entry.action)
            shown.push_back(entry.token);
    auto at = std::find(shown.begin(), shown.end(), entries[size_t(index)].token);
    int from = int(at - shown.begin()), to = from + delta;
    if (to < 0 || to >= int(shown.size()) || from >= int(shown.size()))
        return;
    if (from < to) std::rotate(shown.begin() + from, shown.begin() + from + 1, shown.begin() + to + 1);
    else if (from > to) std::rotate(shown.begin() + to, shown.begin() + from, shown.begin() + from + 1);
    else return;
    auto list = savedTiles;
    size_t next = 0;
    for (auto& token : list) {
        bool wasShown = false;
        for (const auto& entry : entries)
            wasShown = wasShown || (!entry.action && entry.token == token);
        if (wasShown && next < shown.size())
            token = shown[next++];
    }
    Save(list, false);
    selected = to;
}

void FullscreenTiles::Drop(int index, float x, float y) {
    if (index < 0 || index >= int(entries.size()) || entries[size_t(index)].action)
        return;
    const auto original = entries[index].box;
    if (x < 0 || y < 0) return;
    if (x >= original.left && x <= original.right && y >= original.top && y <= original.bottom) return;
    int nearest = -1;
    float distance = 1e20f;
    for (size_t i = 0; i < entries.size(); ++i) {
        const Entry& other = entries[i];
        if (int(i) == index || other.action || !other.visible)
            continue;
        float dx = (other.box.left + other.box.right) / 2 - x, dy = (other.box.top + other.box.bottom) / 2 - y;
        if (dx * dx + dy * dy >= distance)
            continue;
        nearest = int(i);
        distance = dx * dx + dy * dy;
    }
    if (nearest < 0 || distance > 225.f * 225.f * fit * fit)
        return;
    bool after = x > (entries[size_t(nearest)].box.left + entries[size_t(nearest)].box.right) / 2;
    int to = nearest - (index < nearest ? 1 : 0) + (after ? 1 : 0);
    Move(index, to - index);
}

void FullscreenTiles::ActivateEntry(auto& spot) {
    Entry& entry = entries[size_t(spot.entry)];
    if (entry.action) {
        std::wstring key = entry.token;
        if (invoke)
            invoke(key);
    } else {
        float x = (pointer.x - entry.box.left) / fit, y = (pointer.y - entry.box.top) / fit;
        for (const auto& key : entry.tile.spots) {
            if (!Inside(key.rect, x, y))
                continue;
            entry.tile.Press(key.id);
            break;
        }
    }
}

void FullscreenTiles::Activate(const Spot& spot) {
    if (spot.role == kEntry) {
        if (spot.entry < 0 || spot.entry >= int(entries.size()))
            return;
        if (editing)
            selected = spot.entry;
        else {
            ActivateEntry(spot);
        }
    } else if (spot.role == kRemove)
        Remove(spot.entry);
    else if (spot.role == kSize)
        Resize(spot.entry, spot.value);
    else if (spot.role == kMove)
        Move(spot.entry, spot.value == L"-1" ? -1 : 1);
    else if (spot.role == kDone)
        EndEdit();
    else if (spot.role == kAdd) {
        choosing = true;
        pickerScroll = 0;
    }
    else if (spot.role == kChooseClose && spot.value != L"stay")
        choosing = false;
    else if (spot.role == kChoose) {
        choosing = false;
        bool action = spot.value.find(L':') == std::wstring::npos;
        auto list = action ? savedActions : savedTiles;
        auto vacant = action ? std::find(list.begin(), list.end(), std::wstring()) : list.end();
        if (vacant != list.end())
            *vacant = spot.value;
        else
            list.push_back(spot.value);
        Save(list, action);
    }
    if (redraw)
        redraw();
}

void FullscreenTiles::CancelPress() {
    if (host)
        KillTimer(host, kHold);
    if (host && GetCapture() == host && pressed >= 0)
        ReleaseCapture();
    pressed = -1;
    dragging = held = false;
}

void FullscreenTiles::BeginEdit(int index) {
    editing = true;
    selected = index;
    if (redraw)
        redraw();
}
void FullscreenTiles::EndEdit() {
    CancelPress();
    editing = choosing = false;
    selected = -1;
}
void FullscreenTiles::ProbeEdit() { BeginEdit(entries.empty() ? -1 : 0); }
std::string FullscreenTiles::CheckEdits() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return "FAIL: data copy required";
    Json original;
    if (!data::Load(L"settings.json", original))
        return "FAIL: settings unreadable";
    std::string error;
    Json fixture = original;
    fixture.Remove("FullscreenActions");
    fixture.Set("WeatherAutoLocation", Json::Of(false));
    fixture.Set("WeatherPlace", Json::Of(std::wstring()));
    Json tokens = Json::Array();
    for (const wchar_t* token : {L"clock-digital:2x1", L"future-widget:1x1", L"calendar:2x2"})
        tokens.Push(Json::Of(std::wstring(token)));
    fixture.Set("FullscreenTiles", tokens);
    if (!data::Save(L"settings.json", fixture))
        return "FAIL: fixture write";
    Sync(fixture);
    if (entries.size() != 4 || savedActions != std::vector<std::wstring>{L"capture", L"mute"})
        error += "defaults;";
    Resize(0, L"1x1");
    Move(0, 1);
    Json changed = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    auto list = List(changed["FullscreenTiles"]);
    if (list != std::vector<std::wstring>{L"calendar:2x2", L"future-widget:1x1", L"clock-digital:1x1"})
        error += "order/unknown preservation;";
    Remove(0);
    changed = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    if (List(changed["FullscreenTiles"]) != std::vector<std::wstring>{L"future-widget:1x1", L"clock-digital:1x1"})
        error += "remove;";
    Save({}, false);
    Save({}, true);
    if (!entries.empty())
        error += "explicit empty;";
    if (!data::Save(L"settings.json", original))
        error += "restore;";
    Sync(original);
    return error.empty() ? "PASS" : "FAIL: " + error;
}
bool FullscreenTiles::Escape() {
    if (choosing)
        choosing = false;
    else if (editing)
        EndEdit();
    else
        return false;
    if (redraw)
        redraw();
    return true;
}

bool FullscreenTiles::ResolveTileClick(UINT& message, WPARAM& wParam, LPARAM& lParam, float& scale, float& x, float& y, int& hot) {
    if (message == WM_LBUTTONUP && pressed >= 0) {
        Spot clicked = pressSpot;
        bool moved = dragging, longPress = held;
        pointer = D2D1::Point2F(x, y);
        bool click = hot >= 0 && spots[size_t(hot)].role == clicked.role && spots[size_t(hot)].entry == clicked.entry;
        CancelPress();
        if (moved)
            Drop(clicked.entry, x, y);
        else if (click && !longPress)
            Activate(clicked);
        if (redraw)
            redraw();
        return true;
    }
    if (message == WM_MOUSEWHEEL) {
        if (choosing) {
            pickerScroll -= GET_WHEEL_DELTA_WPARAM(wParam) / float(WHEEL_DELTA) * 84;
            if (redraw)
                redraw();
            return true;
        }
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(host, &point);
        hot = Hit(point.x / scale, point.y / scale);
        if (hot >= 0 && spots[size_t(hot)].role == kEntry) {
            auto& entry = entries[size_t(spots[size_t(hot)].entry)];
            if (!entry.action && entry.tile.Scroll(GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA) && redraw)
                redraw();
            return true;
        }
    }
    return choosing && (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP || message == WM_RBUTTONUP);
}

std::optional<bool> FullscreenTiles::HandleTileHold(UINT& message, WPARAM& wParam) {
    if (message == WM_TIMER && wParam == kHold) {
        KillTimer(host, kHold);
        if (pressed >= 0 && pressSpot.role == kEntry) {
            held = true;
            BeginEdit(pressSpot.entry);
        }
        return true;
    }
    if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE) {
        CancelPress();
        return false;
    }
    if (!interactive)
        return false;
    if (message == WM_KEYDOWN && editing) {
        if (wParam == VK_DELETE)
            Remove(selected);
        else if (wParam == VK_LEFT || wParam == VK_RIGHT)
            Move(selected, wParam == VK_LEFT ? -1 : 1);
        else
            return false;
        if (redraw)
            redraw();
        return true;
    }
    return std::nullopt;
}

bool FullscreenTiles::Message(UINT m, WPARAM w, LPARAM l, float scale) {
    if (auto outcome = HandleTileHold(m, w)) return *outcome;
    float x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    int hot = Hit(x, y);
    if (m == WM_RBUTTONUP && hot >= 0 && spots[size_t(hot)].role == kEntry) {
        BeginEdit(spots[size_t(hot)].entry);
        return true;
    }
    if (m == WM_LBUTTONDOWN && hot >= 0) {
        pressSpot = spots[size_t(hot)];
        pressed = hot;
        pressAt = pointer = D2D1::Point2F(x, y);
        dragging = held = false;
        SetCapture(host);
        if (pressSpot.role == kEntry) {
            if (editing)
                selected = pressSpot.entry;
            else
                SetTimer(host, kHold, 600, nullptr);
        }
        if (redraw)
            redraw();
        return true;
    }
    if (m == WM_MOUSEMOVE && pressed >= 0) {
        pointer = D2D1::Point2F(x, y);
        if (std::abs(x - pressAt.x) > 8 || std::abs(y - pressAt.y) > 8) {
            KillTimer(host, kHold);
            if (pressSpot.role == kEntry && !entries[pressSpot.entry].action) {
                if (!editing) BeginEdit(pressSpot.entry);
                dragging = true;
            }
        }
        if (redraw)
            redraw();
        return true;
    }
    return ResolveTileClick(m, w, l, scale, x, y, hot);
}
}  // namespace otb
