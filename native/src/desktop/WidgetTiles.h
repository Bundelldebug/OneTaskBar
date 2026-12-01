#pragma once
#include <windows.h>

#include <map>
#include <string>
#include <vector>

#include <functional>

#include "gfx/Graphics.h"
#include "system/MediaSession.h"
#include "ui/BudsSymbol.h"
#include "system/DeviceLevels.h"

namespace otb {

// C# TileScheme: the colours of a tile. Glass widgets take theirs from the wallpaper (Tinted: a deep shade of its own
// hue on a bright picture, a pale one on a dark one); the weather card is navy with white words.
struct TileScheme {
    D2D1_COLOR_F ink, muted, track, fill, surface;
    bool navy = false;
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
    bool FinishTodo(int index);
    // C# LevelBar: a round track of `box` with the fill at `share` (round-ended, at least its height long), the icon,
    // an optional name and the value.
    void LevelBar(ID2D1DeviceContext* context, const TileScheme& scheme, const D2D1_RECT_F& box, const char* icon, const std::wstring& name,
                  double share, const std::wstring& value, D2D1_COLOR_F fill, const std::wstring& model = L"");
};

}  // namespace otb
