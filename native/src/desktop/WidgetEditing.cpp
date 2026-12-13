// Editing the desktop widgets (C# DesktopWidgetStore and DesktopWidgets Drag / Resize / Remove / Add / Arrange):
// dragging moves a widget on the 24 DIP placement grid and against its neighbours' edges; a right click offers its
// sizes, new widgets, tidying and removal. Changes go to the C# desktop-widgets.json and the widgets are built again.
#include "system/Weather.h"
#include "desktop/DesktopWidgets.h"
#include "desktop/WidgetCatalog.h"
#include "desktop/WidgetDisplay.h"

#include <objbase.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "core/Log.h"
#include "desktop/WidgetHost.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "ui/GlassMenu.h"
#include "ui/Style.h"

namespace otb {

namespace {

constexpr wchar_t kFile[] = L"desktop-widgets.json";
constexpr float kStep = 24, kClearance = 8, kReach = 14;
constexpr size_t kLimit = 24;

std::wstring SpanLabel(const std::wstring& span) { return span.substr(0, 1) + L"×" + span.substr(2); }
float SpanSize(int cells) { return WidgetTile::Span(cells); }

std::wstring NewId() {
    GUID id{};
    CoCreateGuid(&id);
    wchar_t text[40] = L"";
    StringFromGUID2(id, text, 40);
    std::wstring plain;
    for (const wchar_t* c = text; *c; ++c)
        if (*c != L'{' && *c != L'}' && *c != L'-') plain += wchar_t(towlower(*c));
    return plain;
}

struct Area {
    float x, y, w, h;
    bool Touches(const Area& o) const { return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h; }
};

// DesktopWidgetStore.FindFree: the free grid position nearest to the wanted one, or the wanted one if the screen is full.
Area FindFree(const Area& wanted, const std::vector<Area>& blocked, float width, float height) {
    Area best = wanted;
    double nearest = 1e30;
    for (float y = kStep; y + wanted.h <= height; y += kStep)
        for (float x = kStep; x + wanted.w <= width; x += kStep) {
            double distance = double(x - wanted.x) * (x - wanted.x) + double(y - wanted.y) * (y - wanted.y);
            if (distance >= nearest) continue;
            Area clear{x - kClearance, y - kClearance, wanted.w + kClearance * 2, wanted.h + kClearance * 2};
            if (std::any_of(blocked.begin(), blocked.end(), [&](const Area& other) { return clear.Touches(other); })) continue;
            best = Area{x, y, wanted.w, wanted.h};
            nearest = distance;
        }
    return best;
}

float Closest(float value, const std::vector<float>& edges) {
    float best = std::round(value / kStep) * kStep, distance = kReach;
    for (float edge : edges) {
        float gap = std::abs(edge - value);
        if (gap >= distance) continue;
        distance = gap;
        best = edge;
    }
    return std::max(0.f, best);
}

// Reads the file, lets `change` edit its rows and writes it back; false when it could not be read or written.
bool Edit(const std::function<void(std::vector<Json>&)>& change) {
    Json file;
    if (!data::Load(kFile, file)) return false;
    std::vector<Json> rows(file.Items().begin(), file.Items().end());
    change(rows);
    Json next = Json::Array();
    for (auto& row : rows) next.Push(row);
    return data::Save(kFile, next);
}

DesktopWidgets* rebuilding = nullptr;

}  // namespace

// The widgets are built again from the file after this message has been handled (the one asking may be destroyed).
void DesktopWidgets::RebuildSoon() {
    rebuilding = this;
    SetTimer(nullptr, 0, 10, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        if (rebuilding) rebuilding->Rebuild();
        rebuilding = nullptr;
    });
}

void DesktopWidgets::Rebuild() {
    session.reset();
    media = {};
    widgets.clear();
    Start(beside);
}

void DesktopWidgets::Forget() {
    if (rebuilding == this) rebuilding = nullptr;
}

// DesktopWidgets.SnapPosition: flush with a neighbour's edge (14 apart) or the screen's 24 margin when close, else on
// the grid.
void DesktopWidgets::Snap(const Widget& moved, float& x, float& y) const {
    float areaWidth = screens[size_t(moved.screen)].width, areaHeight = screens[size_t(moved.screen)].height;
    std::vector<float> xs{kStep, areaWidth - kStep - moved.width}, ys{kStep, areaHeight - kStep - moved.height};
    for (const auto& other : widgets) {
        if (other.get() == &moved || other->screen != moved.screen) continue;
        float left = other->x, top = other->y, right = left + other->width, bottom = top + other->height;
        for (float edge : {left, right - moved.width, right + WidgetTile::kGap, left - WidgetTile::kGap - moved.width}) xs.push_back(edge);
        for (float edge : {top, bottom - moved.height, bottom + WidgetTile::kGap, top - WidgetTile::kGap - moved.height}) ys.push_back(edge);
    }
    x = std::clamp(Closest(x, xs), 0.f, std::max(0.f, areaWidth - moved.width));
    y = std::clamp(Closest(y, ys), 0.f, std::max(0.f, areaHeight - moved.height));
}

void DesktopWidgets::Move(Widget& widget, float x, float y) {
    widget.x = x;
    widget.y = y;
    Place(widget);
    POINT at{widget.px, widget.py};
    MapWindowPoints(nullptr, GetParent(widget.window), &at, 1);
    SetWindowPos(widget.window, HWND_TOP, at.x, at.y, widget.pw, widget.ph, SWP_NOACTIVATE);
    widget.source.Reset();  // the wallpaper behind the new place
    Paint(widget);
}

void DesktopWidgets::DragTo(Widget& widget, POINT corner, POINT pointer) {
    int target = WidgetScreenAt(screens, pointer);
    widget.borrowed = false;  // placed here by hand
    const WidgetScreen& screen = screens[size_t(target)];
    bool changed = target != widget.screen;
    if (changed) {
        widget.screen = target;
        widget.ReleaseDrawing();
    }
    float x = (corner.x - screen.work.left) / screen.scale, y = (corner.y - screen.work.top) / screen.scale;
    Snap(widget, x, y);
    if (changed || x != widget.x || y != widget.y) Move(widget, x, y);
}

// A drop: a widget left over another moves to the nearest free place, then the places are saved.
void DesktopWidgets::Drop(Widget& widget) {
    Area at{widget.x, widget.y, widget.width, widget.height};
    std::vector<Area> blocked;
    for (const auto& other : widgets)
        if (other.get() != &widget && other->screen == widget.screen) blocked.push_back(Area{other->x, other->y, other->width, other->height});
    if (std::any_of(blocked.begin(), blocked.end(), [&](const Area& other) { return at.Touches(other); })) {
        Area free = FindFree(at, blocked, screens[size_t(widget.screen)].width, screens[size_t(widget.screen)].height);
        Move(widget, free.x, free.y);
    }
    SavePlaces({&widget});
}

void DesktopWidgets::SavePlaces(const std::vector<Widget*>& changed) {
    bool saved = Edit([&](std::vector<Json>& rows) {
        for (auto& row : rows)
            for (const Widget* widget : changed)
                if (row["Id"].String() == widget->id) {
                    if (!widget->borrowed) row.Set("Monitor", Json::Of(screens[size_t(widget->screen)].id));
                    row.Set("X", Json::Of(double(widget->x)));
                    row.Set("Y", Json::Of(double(widget->y)));
                }
    });
    if (!saved) Log("widgets", "places not saved");
}

// DesktopWidgets.Arrange: tidy columns along the right edge of each monitor, keeping the top-to-bottom order.
void DesktopWidgets::Arrange() {
    for (size_t i = 0; i < screens.size(); ++i) ArrangeScreen(int(i));
}

void DesktopWidgets::ArrangeScreen(int screen) {
    std::vector<Widget*> ordered;
    for (auto& widget : widgets)
        if (widget->screen == screen) ordered.push_back(widget.get());
    if (ordered.empty()) return;
    std::stable_sort(ordered.begin(), ordered.end(), [](const Widget* a, const Widget* b) { return a->y != b->y ? a->y < b->y : a->x < b->x; });
    float areaWidth = screens[size_t(screen)].width, areaHeight = screens[size_t(screen)].height;
    float right = areaWidth - kStep, y = kStep, column = 0;
    for (Widget* widget : ordered) {
        if (y > kStep && y + widget->height > areaHeight - kStep) {
            right -= column + WidgetTile::kGap;
            y = kStep;
            column = 0;
        }
        Move(*widget, std::max(0.f, right - widget->width), y);
        column = std::max(column, widget->width);
        y += widget->height + WidgetTile::kGap;
    }
    SavePlaces(ordered);
}

namespace {

// "색": the kind's own colour, or one picked here (ids 300..).
GlassMenuItem ColourMenu(const std::wstring& current) {
    GlassMenuItem menu{4, L"색"};
    menu.children.push_back({300, L"자동", current.empty() ? "next" : nullptr});
    const auto& colours = widgets::Colours();
    for (size_t i = 0; i < colours.size(); ++i) menu.children.push_back({301 + int(i), colours[i].title, current == colours[i].name ? "next" : nullptr});
    return menu;
}

std::wstring ColourName(int choice) {
    const auto& colours = widgets::Colours();
    return choice > 300 && size_t(choice - 301) < colours.size() ? std::wstring(colours[size_t(choice - 301)].name) : std::wstring();
}

}  // namespace

void DesktopWidgets::ApplyEditChoice(auto& widget, auto& kind, POINT& at, std::wstring& id, std::wstring& family, int& choice) {
    if (choice == 1) {
        Arrange();
    } else if (choice == 2) {
        Remove(id);
    } else if (choice == 3) {
        OpenGallery(at);
    } else if (choice == 9) {
        // the widget's own "Bare" flag in desktop-widgets.json (the C# DesktopWidgetSlot.Bare).
        bool next = !widget.bare;
        bool saved = Edit([&](std::vector<Json>& rows) {
            for (auto& row : rows)
                if (row["Id"].String() == id) row.Set("Bare", Json::Of(next));
        });
        if (saved) {
            widget.bare = next;
            widget.source.Reset();
            Paint(widget);
        }
    } else if (choice >= 100 && choice < 200) {
        if (kind && size_t(choice - 100) < kind->spans.size()) Resize(id, family, kind->spans[size_t(choice - 100)]);
    } else if (choice == 200) {
        SetRows({id}, "Open", L"");
    } else if (choice == 201) {
        ChooseApp(id);
    } else if (choice == 202) {
        wchar_t path[MAX_PATH] = L"";
        OPENFILENAMEW file{sizeof(file)};
        file.lpstrFile = path;
        file.nMaxFile = MAX_PATH;
        file.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_NODEREFERENCELINKS;
        if (GetOpenFileNameW(&file)) SetRows({id}, "Open", L"exe:" + std::wstring(path));
    } else if (choice == 203) {
        SetRows({id}, "Open", L"none");
    } else if (choice >= 300) {
        SetRows({id}, "Color", ColourName(choice));
    }
}

void DesktopWidgets::Menu(Widget& widget) {
    if (!data::Writable()) return;
    std::vector<GlassMenuItem> menu;
    const widgets::Kind* kind = widgets::Find(widget.tile.family);
    // Sizes of this widget's family.
    std::wstring own = std::to_wstring(widget.tile.columns) + L"x" + std::to_wstring(widget.tile.rows);
    if (kind) {
        GlassMenuItem sizes{5, L"크기"};
        for (size_t i = 0; i < kind->spans.size(); ++i) sizes.children.push_back({100 + int(i), SpanLabel(kind->spans[i]), kind->spans[i] == own ? "next" : nullptr});
        menu.push_back(sizes);
    }
    menu.push_back(ColourMenu(widget.color));
    // What a click opens (the search and favourite-app widgets open their own things).
    if (widget.tile.family != L"search" && widget.tile.family != L"apps") {
        GlassMenuItem open{6, L"클릭하면 열기"};
        std::wstring standard = widgets::DefaultTarget(widget.tile.family);
        open.children.push_back({200, L"기본 앱 (" + widgets::TargetName(standard) + L")", widget.open.empty() ? "next" : nullptr});
        if (!widget.open.empty() && widget.open != L"none") open.children.push_back({204, widgets::TargetName(widget.open), "next"});
        open.children.push_back({201, L"다른 앱 고르기"});
        open.children.push_back({202, L"파일 고르기"});
        open.children.push_back({203, L"열지 않음", widget.open == L"none" ? "next" : nullptr});
        menu.push_back(open);
    }
    // the card's background on or off.
    menu.push_back({9, widget.bare ? L"배경 표시" : L"배경 제거"});
    menu.push_back({});
    menu.push_back({3, L"위젯 추가"});
    menu.push_back({1, L"정리"});
    menu.push_back({2, L"제거"});
    POINT at;
    GetCursorPos(&at);
    std::wstring id = widget.id, family = widget.tile.family;
    int choice = glass_menu::Run(menu, at);
    ApplyEditChoice(widget, kind, at, id, family, choice);
}

void DesktopWidgets::GroupMenu() {
    if (!data::Writable()) return;
    std::vector<std::wstring> ids;
    for (const Widget* widget : Selection()) ids.push_back(widget->id);
    std::wstring count = std::to_wstring(ids.size());
    std::vector<GlassMenuItem> menu;
    menu.push_back(ColourMenu(L"?"));
    menu.push_back({1, L"선택 해제"});
    menu.push_back({2, L"선택한 위젯 제거 (" + count + L")"});
    POINT at;
    GetCursorPos(&at);
    int choice = glass_menu::Run(menu, at);
    if (choice == 1) {
        ClearSelection();
    } else if (choice == 2) {
        chosen.clear();
        Edit([&](std::vector<Json>& rows) {
            rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const Json& row) { return std::find(ids.begin(), ids.end(), row["Id"].String()) != ids.end(); }), rows.end());
        });
        RebuildSoon();
    } else if (choice >= 300) {
        SetRows(ids, "Color", ColourName(choice));
    }
}

void DesktopWidgets::SetRows(const std::vector<std::wstring>& ids, const char* field, const std::wstring& value) {
    bool saved = Edit([&](std::vector<Json>& rows) {
        for (auto& row : rows) {
            if (std::find(ids.begin(), ids.end(), row["Id"].String()) == ids.end()) continue;
            if (value.empty()) row.Remove(field);
            else row.Set(field, Json::Of(value));
        }
    });
    if (saved) RebuildSoon();
}

void DesktopWidgets::ChooseApp(const std::wstring& id) {
    if (!picker) picker = std::make_unique<AppPicker>();
    picker->chosen = [this, id](const std::wstring& appId) { SetRows({id}, "Open", L"app:" + appId); };
    picker->Open();
}

// A group dropped over other widgets moves, one widget at a time, to free places; then all places are saved.
void DesktopWidgets::DropGroup() {
    std::vector<Widget*> group = Selection();
    std::vector<Widget*> settled;
    for (Widget* widget : group) {
        Area at{widget->x, widget->y, widget->width, widget->height};
        std::vector<Area> blocked;
        for (const auto& other : widgets) {
            bool waiting = other->selected && std::find(settled.begin(), settled.end(), other.get()) == settled.end();
            if (other.get() != widget && !waiting && other->screen == widget->screen) blocked.push_back(Area{other->x, other->y, other->width, other->height});
        }
        if (std::any_of(blocked.begin(), blocked.end(), [&](const Area& other) { return at.Touches(other); })) {
            Area free = FindFree(at, blocked, screens[size_t(widget->screen)].width, screens[size_t(widget->screen)].height);
            Move(*widget, free.x, free.y);
        }
        settled.push_back(widget);
    }
    SavePlaces(group);
}

bool DesktopWidgets::OpenGallery(std::optional<POINT> anchor) {
    if (!data::Writable()) return false;
    ShowGallery(anchor);
    return true;
}

void DesktopWidgets::ProbeGallery(bool open) {
    if (open) ShowGallery(std::nullopt);
    else if (gallery) gallery->Hide();
}

void DesktopWidgets::FindGalleryScreen() {
    std::vector<WidgetGallery::Choice> choices;
    // By category, in the catalog's order within each.
    for (int category = 0; category < int(widgets::Categories().size()); ++category)
        for (const auto& kind : widgets::Kinds())
            if (kind.category == category)
                for (const auto& span : kind.spans)
                    choices.push_back({kind.key, span, std::wstring(kind.title) + L" " + SpanLabel(span), category});
    gallery = std::make_unique<WidgetGallery>(std::move(choices));
    gallery->add = [this](const std::wstring& family, const std::wstring& span, int screen, std::optional<POINT> at) -> std::wstring {
        if (!data::Writable()) return L"C# One TaskBar이 실행 중이라 저장하지 않습니다";

        if (screens.empty()) screens = ReadWidgetScreens();
        if (screen < 0 || size_t(screen) >= screens.size()) return L"";
        Json slots;
        data::Load(kFile, slots);
        size_t count = 0;
        for (const auto& slot : slots.Items()) {
            if (FindWidgetScreen(screens, slot["Monitor"].String()) == screen) {
                ++count;
            }
        }
        if (count >= kLimit) {
            return L"위젯은 " + std::to_wstring(kLimit) + L"개까지 둘 수 있습니다";
        }
        // The nearest free place to where the desktop menu was opened, else from the top left.
        float x = kStep, y = kStep;
        if (at) {
            x = (at->x - screens[size_t(screen)].work.left) / screens[size_t(screen)].scale;
            y = (at->y - screens[size_t(screen)].work.top) / screens[size_t(screen)].scale;
        }
        Add(family, span, screen, x, y);
        if (const auto* known = widgets::Find(family)) return std::wstring(known->title) + L" " + SpanLabel(span) + L" 위젯을 추가했습니다";
        return L"";
    };
}

void DesktopWidgets::ShowGallery(std::optional<POINT> anchor) {
    if (screens.empty()) screens = ReadWidgetScreens();
    if (screens.empty()) return;
    if (!gallery) {
        FindGalleryScreen();
    }
    gallery->scheme = TileScheme::Plain(style::Dark());  // TileScheme.Desktop
    gallery->coloured = glass && style::Fluid();
    gallery->squircle = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["SquircleIcons"].Bool(false);
    gallery->Open(screens, anchor);
}

// A new size is a new tile at the nearest free place from where it was.
void DesktopWidgets::Resize(const std::wstring& id, const std::wstring& family, const std::wstring& span) {
    float w = SpanSize(span[0] - L'0'), h = SpanSize(span[2] - L'0');
    int screen = -1;
    for (const auto& other : widgets)
        if (other->id == id) screen = other->screen;
    if (screen < 0) return;
    float areaWidth = screens[size_t(screen)].width, areaHeight = screens[size_t(screen)].height;
    std::vector<Area> blocked;
    Area wanted{kStep, kStep, w, h};
    for (const auto& other : widgets) {
        if (other->id == id) wanted = Area{std::clamp(other->x, 0.f, std::max(0.f, areaWidth - w)), std::clamp(other->y, 0.f, std::max(0.f, areaHeight - h)), w, h};
        else if (other->screen == screen) blocked.push_back(Area{other->x, other->y, other->width, other->height});
    }
    if (std::any_of(blocked.begin(), blocked.end(), [&](const Area& other) { return wanted.Touches(other); })) wanted = FindFree(wanted, blocked, areaWidth, areaHeight);
    Edit([&](std::vector<Json>& rows) {
        for (auto& row : rows)
            if (row["Id"].String() == id) {
                row.Set("Key", Json::Of(family + L":" + span));
                row.Set("X", Json::Of(double(wanted.x)));
                row.Set("Y", Json::Of(double(wanted.y)));
                row.Set("Width", Json::Of(double(w)));
                row.Set("Height", Json::Of(double(h)));
            }
    });
    RebuildSoon();
}

void DesktopWidgets::Add(const std::wstring& family, const std::wstring& span, int screen, float nearX, float nearY) {
    if (screen < 0 || size_t(screen) >= screens.size()) return;
    float w = SpanSize(span[0] - L'0'), h = SpanSize(span[2] - L'0');
    std::vector<Area> blocked;
    for (const auto& other : widgets)
        if (other->screen == screen) blocked.push_back(Area{other->x, other->y, other->width, other->height});
    Area chosen = FindFree(Area{nearX, nearY, w, h}, blocked, screens[size_t(screen)].width, screens[size_t(screen)].height);
    std::wstring monitor = screens[size_t(screen)].id;
    Edit([&](std::vector<Json>& rows) {
        size_t count = std::count_if(rows.begin(), rows.end(), [&](const Json& row) {
            return FindWidgetScreen(screens, row["Monitor"].String()) == screen;
        });
        if (count >= kLimit) {
            return;
        }
        Json row = Json::Object();
        row.Set("Id", Json::Of(NewId()));
        row.Set("Key", Json::Of(family + L":" + span));
        row.Set("Monitor", Json::Of(monitor));
        row.Set("X", Json::Of(double(chosen.x)));
        row.Set("Y", Json::Of(double(chosen.y)));
        row.Set("Width", Json::Of(double(w)));
        row.Set("Height", Json::Of(double(h)));
        rows.push_back(row);
    });
    RebuildSoon();
}

void DesktopWidgets::Remove(const std::wstring& id) {
    Edit([&](std::vector<Json>& rows) { rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const Json& row) { return row["Id"].String() == id; }), rows.end()); });
    RebuildSoon();
}

void DesktopWidgets::CheckCreatedWidget(auto& step, auto& again, auto& area, auto& apart, auto& find, auto& row) {
    size_t count = widgets.size();
    step(count > 0 && data::Writable());
    std::vector<std::wstring> before;
    for (const auto& widget : widgets) before.push_back(widget->id);
    Add(L"search", L"2x1", 0, kStep, kStep);
    again();
    std::wstring added;
    for (const auto& widget : widgets)
        if (std::find(before.begin(), before.end(), widget->id) == before.end()) added = widget->id;
    step(widgets.size() == count + 1 && !added.empty());
    Resize(added, L"search", L"4x1");
    again();
    Widget* made = find(added);
    step(made && made->width == SpanSize(4) && row(added)["Key"].String() == L"search:4x1");
    if (made && !before.empty()) {
        // Dropped on top of another widget: it moves to a free place, and that place is what is saved.
        Widget* other = find(before.front());
        made->screen = other->screen;
        Move(*made, other->x, other->y);
        Drop(*made);
        bool clear = true;
        for (const auto& widget : widgets)
            if (widget.get() != made && area(*widget).Touches(area(*made))) clear = false;
        step(clear && std::abs(float(row(added)["X"].Number(-1)) - made->x) < .5f && std::abs(float(row(added)["Y"].Number(-1)) - made->y) < .5f);
        float x = other->x + 5, y = other->y + other->height + WidgetTile::kGap + 5;
        Snap(*made, x, y);
        step(x == other->x);
    }
    Arrange();
    float right = 0;
    for (const auto& widget : widgets)
        if (widget->screen == 0) right = std::max(right, widget->x + widget->width);
    step(apart() && !screens.empty() && std::abs(right - (screens[0].width - kStep)) < .5f);
    Remove(added);
    again();
    step(widgets.size() == count && row(added)["Id"].String().empty());
}

std::string DesktopWidgets::EditTest() {
    if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) == 0) return "";
    std::string report;
    auto step = [&](bool ok) { report += ok ? "1" : "0"; };
    auto again = [&] {
        Forget();
        Rebuild();
    };
    auto area = [](const Widget& w) { return Area{w.x, w.y, w.width, w.height}; };
    auto apart = [&] {
        for (size_t a = 0; a < widgets.size(); ++a)
            for (size_t b = a + 1; b < widgets.size(); ++b)
                if (widgets[a]->screen == widgets[b]->screen && area(*widgets[a]).Touches(area(*widgets[b]))) return false;
        return true;
    };
    auto find = [&](const std::wstring& id) -> Widget* {
        for (auto& widget : widgets)
            if (widget->id == id) return widget.get();
        return nullptr;
    };
    auto row = [](const std::wstring& id) {
        Json file;
        data::Load(kFile, file);
        for (const auto& item : file.Items())
            if (item["Id"].String() == id) return item;
        return Json();
    };
    CheckCreatedWidget(step, again, area, apart, find, row);
    return report;
}

}  // namespace otb

namespace otb {

bool DesktopWidgets::ArrangeNow(std::optional<std::wstring> monitor) {
    if (!data::Writable() || widgets.empty()) {
        return false;
    }
    if (monitor) {
        int screen = FindWidgetScreen(screens, *monitor);
        if (screen < 0) {
            return false;
        }
        ArrangeScreen(screen);
    } else {
        Arrange();
    }
    return true;
}

void DesktopWidgets::WriteDefaultSlot(int& screen, int& target, float& areaHeight, auto& layout, float& top,
    float& left, std::wstring& monitor, auto& rows) {
    if (screen < 0) {
        rows.clear();
    } else {
        widgets::KeepOtherDisplays(rows, screens, target);
    }
    float y = top;
    for (const auto& line : layout) {
        float height = SpanSize(line.front().second[2] - L'0');
        if (y + height > areaHeight - 8) break;
        float x = left;
        for (const auto& [family, span] : line) {
            float w = SpanSize(span[0] - L'0'), h = SpanSize(span[2] - L'0');
            Json row = Json::Object();
            row.Set("Id", Json::Of(NewId()));
            row.Set("Key", Json::Of(family + L":" + span));
            row.Set("Monitor", Json::Of(monitor));
            row.Set("X", Json::Of(double(x)));
            row.Set("Y", Json::Of(double(y)));
            row.Set("Width", Json::Of(double(w)));
            row.Set("Height", Json::Of(double(h)));
            rows.push_back(row);
            x += w + WidgetTile::kGap;
        }
        y += height + WidgetTile::kGap;
    }
}

// The default arrangement: a block four cells wide against the right edge of the primary monitor, a big clock over
// weather and calendar, what is playing, the PC at a glance, favourite apps and search; row by row while it fits.
bool DesktopWidgets::WriteDefault(int screen) {
    if (screens.empty()) screens = ReadWidgetScreens();
    int target = screen < 0 ? 0 : screen;
    if (!data::Writable() || size_t(target) >= screens.size() || screens[size_t(target)].width < SpanSize(4) + kStep * 2) {
        return false;
    }
    float areaWidth = screens[size_t(target)].width, areaHeight = screens[size_t(target)].height;
    SYSTEM_POWER_STATUS power{};
    bool battery = GetSystemPowerStatus(&power) && !(power.BatteryFlag & 128) && power.BatteryFlag != 255;
    bool weather = Weather::Instance().Configured();
    const std::vector<std::vector<std::pair<std::wstring, std::wstring>>> layout = {
        {{L"clock-digital", L"4x2"}},
        {{weather ? L"weather" : L"date", L"2x2"}, {L"calendar", L"2x2"}},
        {{L"player", L"4x1"}},
        {{L"system", L"2x2"}, {battery ? L"power-list" : L"storage", L"2x2"}},
        {{L"apps", L"4x1"}},
        {{L"search", L"4x1"}}};
    float left = areaWidth - kStep - SpanSize(4), top = kStep;
    std::wstring monitor = screens[size_t(target)].id;
    return Edit([&](std::vector<Json>& rows) {
        WriteDefaultSlot(screen, target, areaHeight, layout, top, left, monitor, rows);
    });
}

bool DesktopWidgets::ResetDefault(std::optional<std::wstring> monitor) {
    if (screens.empty()) {
        screens = ReadWidgetScreens();
    }
    int screen = monitor ? FindWidgetScreen(screens, *monitor) : -1;
    if ((monitor && screen < 0) || !WriteDefault(screen)) {
        return false;
    }
    chosen.clear();
    RebuildSoon();
    return true;
}

}  // namespace otb
