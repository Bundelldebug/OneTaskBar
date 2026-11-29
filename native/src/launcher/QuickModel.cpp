#include "launcher/QuickModel.h"

#include <algorithm>

#include "core/Json.h"
#include "launcher/QuickToggles.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"

namespace otb {

namespace {

constexpr wchar_t kLayoutFile[] = L"quick-layout-9.json", kOrderFile[] = L"quick-toggle-order-9.json";

bool Has(const std::vector<std::wstring>& list, const std::wstring& key) { return std::find(list.begin(), list.end(), key) != list.end(); }

int MinimumColumns(const std::wstring& key) { return key == L"media" ? 2 : 1; }

// QuickWidgetLayout.Keys: the group, the sliders, the player and every toggle.
bool Known(const std::wstring& key) { return key == L"toggles" || key == L"brightness" || key == L"volume" || key == L"media" || toggles::Find(key); }

// QuickWidgetLayout.Defaults.
std::vector<QuickSlot> Defaults() {
    std::vector<QuickSlot> list = {
        {L"wifi", 0, 0, 2, 1},       {L"bluetooth", 2, 0, 2, 1},     {L"toggles", 0, 1, 4, 2},     {L"brightness", 0, 3, 3, 1},
        {L"theme", 3, 3, 1, 1},      {L"volume", 0, 4, 3, 1},        {L"mute", 3, 4, 1, 1},        {L"media", 0, 5, 4, 2},
        {L"devices", 0, 7, 2, 1},    {L"buds", 2, 7, 2, 1},          {L"windows", 0, 8, 2, 1},     {L"capture", 2, 8, 2, 1},
        {L"manager", 2, 7, 2, 1, true},          {L"ai-select", 0, 10, 2, 1, true},      {L"quick-share", 2, 10, 2, 1, true},
        {L"second-screen", 0, 11, 2, 1, true},   {L"storage-share", 0, 9, 2, 1, true},   {L"camera-share", 0, 12, 2, 1, true},
        {L"night-light", 1, 9, 1, 1, true},      {L"dnd", 0, 11, 1, 1, true},            {L"efficiency", 1, 11, 1, 1, true},
        {L"awake", 2, 11, 1, 1, true},           {L"animations", 3, 11, 1, 1, true},     {L"startup", 0, 9, 1, 1, true},
        {L"slider-scroll", 1, 12, 1, 1, true}};
    // The settings switches, hidden, four to a row from 13.
    int index = 0;
    for (const wchar_t* key : {L"blur", L"charge-motion", L"hover", L"running-dots", L"seconds", L"notification-popups", L"buds-popup", L"dock-theme",
                               L"solid-dock", L"duo", L"numbers", L"window-drop", L"cover", L"charge-sound", L"emergency-exit", L"native-start",
                               L"native-search", L"native-switcher", L"native-center", L"native-quick", L"native-button", L"notification-sync"}) {
        list.push_back({key, index % 4, 13 + index / 4, 1, 1, true});
        ++index;
    }
    return list;
}

bool Overlaps(const QuickSlot& a, const QuickSlot& b) {
    return !a.hidden && !b.hidden && a.x < b.x + b.columns && b.x < a.x + a.columns && a.y < b.y + b.rows && b.y < a.y + a.rows;
}

}  // namespace

void QuickLayout::Load() {
    presentation = false;
    Json file = Json::ReadFile(LegacyDataFolder() + L"\\" + kLayoutFile);
    std::vector<QuickSlot> saved;
    for (const auto& row : file.Items()) {
        QuickSlot slot;
        slot.key = row["Key"].String();
        slot.x = int(row["X"].Number());
        slot.y = int(row["Y"].Number());
        slot.columns = int(row["Columns"].Number(1));
        slot.rows = int(row["Rows"].Number(1));
        slot.hidden = row["Hidden"].Bool();
        saved.push_back(slot);
    }
    if (saved.empty()) items = Defaults();
    else Restore(saved);
}

bool QuickLayout::Save() const {
    if (presentation) return false;
    Json file = Json::Array();
    for (const auto& slot : items) {
        Json row = Json::Object();
        row.Set("Key", Json::Of(slot.key));
        row.Set("X", Json::Of(double(slot.x)));
        row.Set("Y", Json::Of(double(slot.y)));
        row.Set("Columns", Json::Of(double(slot.columns)));
        row.Set("Rows", Json::Of(double(slot.rows)));
        row.Set("Hidden", Json::Of(slot.hidden));
        file.Push(row);
    }
    return data::Save(kLayoutFile, file);
}

void QuickLayout::Reset() { items = Defaults(); }

const QuickSlot* QuickLayout::Find(const std::wstring& key) const {
    for (const auto& slot : items)
        if (slot.key == key) return &slot;
    return nullptr;
}

QuickSlot* QuickLayout::Mutable(const std::wstring& key) { return const_cast<QuickSlot*>(Find(key)); }

void QuickLayout::Restore(const std::vector<QuickSlot>& saved) {
    std::vector<QuickSlot> clean;
    std::vector<std::wstring> taken;
    int keys = int(Defaults().size());
    for (size_t i = 0; i < saved.size() && i < 48; ++i) {
        QuickSlot slot = saved[i];
        if (!Known(slot.key) || Has(taken, slot.key)) continue;
        taken.push_back(slot.key);
        slot.columns = std::clamp(slot.columns, MinimumColumns(slot.key), 4);
        slot.rows = std::clamp(slot.rows, MinimumRows(slot.key), kMaximumHeight);
        if (Slider(slot.key) && slot.columns > 1 && slot.rows > 1) slot.rows = 1;
        slot.x = std::clamp(slot.x, 0, 4 - slot.columns);
        slot.y = std::clamp(slot.y, 0, kMaximumRow + keys * kMaximumHeight);
        clean.push_back(slot);
    }
    for (const auto& slot : Defaults())
        if (!Has(taken, slot.key)) clean.push_back(slot);
    items = clean;
    Pack(L"");
}

QuickLayout QuickLayout::Presented(bool mediaIdle, int expandedRows) const {
    QuickLayout shown = *this;
    const QuickSlot* media = Find(L"media");
    bool compact = mediaIdle && media && !media->hidden && media->columns == 4 && media->rows == 2;
    if (!compact && !expandedRows) return shown;
    shown.presentation = true;
    if (compact) {
        shown.Resize(L"media", 4, 1, false);
        for (auto& slot : shown.items)
            if (slot.y >= media->y + 2) --slot.y;
    }
    if (expandedRows) shown.Resize(L"toggles", 4, expandedRows, false);
    return shown;
}

bool QuickLayout::Move(const std::wstring& key, int x, int y) {
    QuickSlot* slot = Mutable(key);
    if (!slot || slot->hidden) return false;
    x = std::clamp(x, 0, 4 - slot->columns);
    y = std::clamp(y, 0, kMaximumRow);
    if (slot->x == x && slot->y == y) return false;
    slot->x = x;
    slot->y = y;
    Pack(key);
    return true;
}

bool QuickLayout::Resize(const std::wstring& key, int columns, int rows, bool vertical) {
    QuickSlot* slot = Mutable(key);
    if (!slot || slot->hidden) return false;
    columns = std::clamp(columns, MinimumColumns(key), 4);
    rows = std::clamp(rows, MinimumRows(key), kMaximumHeight);
    if (Slider(key)) {
        if (vertical) columns = 1;
        else rows = 1;
    }
    if (slot->columns == columns && slot->rows == rows) return false;
    slot->columns = columns;
    slot->rows = rows;
    slot->x = std::min(slot->x, 4 - columns);
    Pack(key);
    return true;
}

void QuickLayout::SetHidden(const std::wstring& key, bool hidden) {
    QuickSlot* slot = Mutable(key);
    if (!slot || slot->hidden == hidden) return;
    slot->hidden = hidden;
    if (!hidden) PlaceFirst(key);
}

void QuickLayout::PlaceFirst(const std::wstring& key) {
    QuickSlot* slot = Mutable(key);
    if (!slot || slot->hidden) return;
    int bottom = 0;
    for (const auto& other : items)
        if (&other != slot && !other.hidden) bottom = std::max(bottom, other.y + other.rows);
    for (int y = 0; y <= bottom; ++y)
        for (int x = 0; x <= kColumns - slot->columns; ++x) {
            slot->x = x;
            slot->y = y;
            bool free = true;
            for (const auto& other : items)
                if (&other != slot && Overlaps(*slot, other)) free = false;
            if (free) return;
        }
}

void QuickLayout::Pack(const std::wstring& priority) {
    std::vector<const QuickSlot*> placed;
    std::vector<QuickSlot*> rest;
    for (auto& slot : items) {
        if (slot.hidden) continue;
        if (slot.key == priority) placed.push_back(&slot);
        else rest.push_back(&slot);
    }
    std::stable_sort(rest.begin(), rest.end(), [](const QuickSlot* a, const QuickSlot* b) { return a->y != b->y ? a->y < b->y : a->x < b->x; });
    for (QuickSlot* slot : rest) {
        auto blocked = [&] {
            for (const QuickSlot* other : placed)
                if (Overlaps(*slot, *other)) return true;
            return false;
        };
        while (blocked()) ++slot->y;
        placed.push_back(slot);
    }
}

void QuickOrder::Load() {
    const auto& defaults = toggles::Order();
    keys = defaults;
    outside.clear();
    for (const auto& key : defaults)
        if (toggles::DefaultOutside(key)) outside.push_back(key);
    Json file = Json::ReadFile(LegacyDataFolder() + L"\\" + kOrderFile);
    if (file.IsNull()) return;
    // An older file is just the order.
    bool plain = file.Type() == Json::Kind::Array;
    const Json& order = plain ? file : file["Order"];
    std::vector<std::wstring> saved, clean;
    for (const auto& item : order.Items()) saved.push_back(item.String());
    for (const auto& key : saved)
        if (toggles::Find(key) && !Has(clean, key)) clean.push_back(key);
    for (const auto& key : defaults)
        if (!Has(clean, key)) clean.push_back(key);
    keys = clean;
    if (plain) return;
    outside.clear();
    for (const auto& key : defaults)
        if (toggles::DefaultOutside(key) && !Has(saved, key)) outside.push_back(key);
    for (const auto& item : file["Outside"].Items())
        if (toggles::Find(item.String()) && !Has(outside, item.String())) outside.push_back(item.String());
}

std::vector<std::wstring> QuickOrder::Members() const {
    std::vector<std::wstring> members;
    for (const auto& key : keys)
        if (!Has(outside, key)) members.push_back(key);
    return members;
}

bool QuickOrder::Contains(const std::wstring& key) const { return toggles::Find(key) && !Has(outside, key); }

bool QuickOrder::Move(const std::wstring& source, const std::wstring& target, bool after) {
    std::vector<std::wstring> next = keys;
    auto from = std::find(next.begin(), next.end(), source);
    if (source == target || from == next.end()) return false;
    next.erase(from);
    auto to = std::find(next.begin(), next.end(), target);
    if (to == next.end()) return false;
    next.insert(to + (after ? 1 : 0), source);
    return next != keys && Commit(next, outside);
}

bool QuickOrder::Extract(const std::wstring& key) {
    if (!Contains(key)) return false;
    auto out = outside;
    out.push_back(key);
    return Commit(keys, out);
}

bool QuickOrder::Regroup(const std::wstring& key) {
    if (!toggles::Find(key) || !Has(outside, key)) return false;
    auto next = keys, out = outside;
    next.erase(std::remove(next.begin(), next.end(), key), next.end());
    next.push_back(key);
    out.erase(std::remove(out.begin(), out.end(), key), out.end());
    return Commit(next, out);
}

bool QuickOrder::Commit(const std::vector<std::wstring>& order, const std::vector<std::wstring>& out) {
    Json file = Json::Object(), orderRows = Json::Array(), outRows = Json::Array();
    for (const auto& key : order) orderRows.Push(Json::Of(key));
    for (const auto& key : out) outRows.Push(Json::Of(key));
    file.Set("Order", orderRows);
    file.Set("Outside", outRows);
    if (!data::Save(kOrderFile, file)) return false;
    keys = order;
    outside = out;
    return true;
}

}  // namespace otb
