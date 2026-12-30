#pragma once
#include <windows.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <functional>

#include "gfx/Graphics.h"
#include "gfx/Colours.h"
#include "system/MediaSession.h"
#include "ui/BudsSymbol.h"
#include "system/DeviceLevels.h"
#include "shell/Pins.h"
#include "system/WifiWatcher.h"

namespace otb {

namespace google_tasks {
struct Reminder;
}

// C# TileScheme: the colours of a tile. Glass widgets take theirs from the wallpaper (Tinted: a deep shade of its own
// hue on a bright picture, a pale one on a dark one); the weather card is navy with white words.
struct TileScheme {
    D2D1_COLOR_F ink, muted, track, fill, surface;
    bool navy = false;
    // plain cards keep level colours, green #5FBF6B and red #E25C5C at 20 %
    // or less; tiles tinted from the wallpaper stay one colour.
    bool monochrome = false;
    D2D1_COLOR_F Level(int percent) const {
        if (monochrome) return ink;
        return percent <= 20 ? D2D1::ColorF(colour::kWidgetLow) : D2D1::ColorF(colour::kWidgetCharged);
    }
    // InfoTileDevices.StorageFill / MemoryFill.
    D2D1_COLOR_F Storage() const { return monochrome ? fill : D2D1::ColorF(colour::kWidgetStorage); }
    D2D1_COLOR_F Memory() const { return monochrome ? fill : D2D1::ColorF(colour::kWidgetMemory); }
    // The widget's own colour behind white words.
    bool coloured = false;
    static TileScheme Coloured();
    static TileScheme Tinted(COLORREF average);
    static TileScheme Navy();
    // TileScheme.Desktop: the plain light or dark card of widgets without the glass.
    static TileScheme Plain(bool dark);
};

// One widget's tile (C# InfoTile): drawn at its design size (cells of 88 with 14 between) and scaled into the card by
// the host. Keys and spots record the presses a tile takes.
struct WidgetTile {
    std::wstring family;  // "clock-digital", "calendar", ...
    int columns = 2, rows = 2;
    int calendarShift = 0;  // CalendarTile: months from this one
    std::map<int, std::wstring> holidays;
    int holidayYear = 0;
    int listFirst = 0, listLast = 0;  // TodoTile: the first row shown and the last it can scroll to

    struct Spot {
        D2D1_RECT_F rect;  // design units
        int id;
    };
    std::vector<Spot> spots;
    // The widget window: tiles with data from other threads (the weather) post kRefresh to it when that data arrives.
    HWND host = nullptr;
    static constexpr UINT kRefresh = WM_APP + 40;
    // The player's media (set by the host before Draw) and the host's commands for keys the tile does not handle itself
    // (20 previous, 21 play/pause, 22 next, 23 open the playing app, 30 open the search).
    const MediaSession::State* media = nullptr;
    // What a player or search tile asks of its owner: these ids, in this range.
    enum Asked { kAskPrevious = 20, kAskPlay, kAskNext, kAskApp, kAskSearch = 30 };
    std::function<void(int)> action;
    Com<ID2D1Bitmap> cover;  // the player's cover on the host's render target
    unsigned coverVersion = ~0u;

    static constexpr float kCell = 88, kGap = 14;
    static float Span(int cells) { return cells * kCell + (cells - 1) * kGap; }
    float Width() const { return Span(columns); }
    float Height() const { return Span(rows); }
    // InfoTile.Pill: one-row wide tiles are pills; others keep the card corner.
    bool Pill() const { return rows == 1 && columns > 1; }
    bool Known() const;

    void Draw(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now);
    // A press on `id`: true when the tile changed (it is drawn again).
    bool Press(int id);
    // The wheel over a list: true when it moved.
    bool Scroll(int steps);
    // How often the tile changes: the next redraw in milliseconds from `now`.
    UINT NextChange(const SYSTEMTIME& now) const;
    static bool CheckBuds();
    // The squircle icon option, for the favourite apps.
    bool squircle = false;
    // A gallery picture: no disk walk for the photo.
    bool preview = false;
    // A favourite app of the last Draw (spot id 40 + index), or null.
    const Pin* App(int id) const { return id >= 40 && size_t(id - 40) < apps.size() ? &apps[size_t(id - 40)] : nullptr; }
    // Releases everything made on the render target it was drawn on.
    void DropDrawing();

private:
    BudsSymbol budsSymbol;
    // Supplied only by the isolated device-widget fixture; live tiles use the real readers.
    std::function<std::vector<DeviceLevel>()> deviceReader;
    std::function<int()> pcReader;
    void DrawClock(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now);
    void DrawCalendar(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now);
    void DrawWeather(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawPowerList(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawCare(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawPlayer(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawSearch(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawMoon(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawRain(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawGauges(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawAnalog(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now);
    void DrawDual(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now);
    void DrawTodo(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawTodoHeader(ID2D1DeviceContext* context, const TileScheme& scheme, ID2D1SolidColorBrush* ink, float left, float right, float& top);
    void DrawTodoRow(ID2D1DeviceContext* context, const TileScheme& scheme, ID2D1SolidColorBrush* ink, const google_tasks::Reminder& item, int index,
                     const D2D1_RECT_F& line);
    void DrawBriefing(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now);
    void DrawDate(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now);
    void DrawProgress(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now);
    void DrawSystem(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawAiUsage(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawAiUsageRow(ID2D1DeviceContext* context, const TileScheme& scheme, const auto& e, ID2D1SolidColorBrush* brush, float padX,
                        float ry, float rowH);
    void DrawNetwork(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawStorage(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawApps(ID2D1DeviceContext* context, const TileScheme& scheme);
    void DrawPhoto(ID2D1DeviceContext* context, const TileScheme& scheme);
    // What the live tiles carry from one draw to the next.
    ULONGLONG idleBefore = 0, busyBefore = 0, networkAt = 0, photoDue = 0;
    double load = -1, downRate = -1, upRate = -1;
    long long receivedBefore = -1, sentBefore = -1;
    std::shared_ptr<WifiWatcher> wifi;
    std::vector<Pin> apps;
    std::map<std::wstring, Com<ID2D1Bitmap>> icons;
    Com<IWICBitmap> photoSource;
    Com<ID2D1Bitmap> photo;
    bool FinishTodo(int index);
    // C# LevelBar: a round track of `box` with the fill at `share` (round-ended, at least its height long), the icon,
    // an optional name and the value.
    void LevelBar(ID2D1DeviceContext* context, const TileScheme& scheme, const D2D1_RECT_F& box, const char* icon, const std::wstring& name,
                  double share, const std::wstring& value, D2D1_COLOR_F fill, const std::wstring& model = L"");

    void DrawPlayerArt(ID2D1DeviceContext*& context, auto& scheme, float& width, float& height, bool& active,
        std::wstring& text, auto& brush);
    static void CaptureBudsScenes(bool& passed, auto& scenes);
    static Com<ID2D1Bitmap> ReadBudsImage(auto& context, auto& tile, std::wstring& model, int& width, int& height,
        auto& scheme, const wchar_t*& name);
    static void CheckBudsGauges(bool& installed, auto& context, bool& passed, auto& cases, auto& scenes,
        const wchar_t*& family);
    void DrawGaugeStops(ID2D1DeviceContext*& context, auto& scheme, auto& items, int& across, float& cell,
        float& tall, float& scale, float& top);
    void DrawClockHalf(ID2D1DeviceContext*& context, auto& scheme, const SYSTEMTIME& now, float& height, float& width,
        std::wstring& id, std::wstring& here, SYSTEMTIME& there, auto& gap);
    void DrawCareSettings(ID2D1DeviceContext*& context, auto& scheme, float& width, float& height, bool& wide, bool& named);
    void DrawSystemMetrics(ID2D1DeviceContext*& context, auto& scheme, float& height, float& width);
    void DrawAppPin(ID2D1DeviceContext*& context, int& pixels, auto& pin, std::wstring& key, auto& found);
    void ResolveCalendarMonth(int& month, int& year);
    void DrawTodayHighlight(ID2D1DeviceContext*& context, auto& scheme, const SYSTEMTIME& now, bool& large,
        auto& todayFill, int& day, D2D1_RECT_F& box);
    void HandleCalendarNavigation(ID2D1DeviceContext*& context, auto& scheme, float& key, float& arrow, float& titleSize,
        float& left, float& top, float& right, const std::wstring& title, float& header);
    struct CalendarLayout;
    void DrawCalendarDays(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now,
        CalendarLayout& layout, int year, int month, bool pale, D2D1_COLOR_F sunday);
};

}  // namespace otb
