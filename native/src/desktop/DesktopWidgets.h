#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "desktop/AppPicker.h"
#include "desktop/Wallpaper.h"
#include "desktop/WidgetGallery.h"
#include "desktop/WidgetScreens.h"
#include "desktop/WidgetTiles.h"

namespace otb {

// The desktop widgets (C# DesktopWidgets / DesktopWidgetView, UI 9.5 glass): the widgets of the C# desktop-widgets.json
// on their monitors, each a layered child window of the desktop's icon view (as C#: never a top-level window),
// painted with Direct2D: the wallpaper behind it blurred (at half detail, C# WidgetMaterial), the glass or plain
// card in the wallpaper's tint (navy for the weather), the Glass95 optics, its 1 px light rim, and the tile scaled into
// it. Tiles redraw when they change (the clock with the minute); nothing else runs.
class DesktopWidgets {
public:
    DesktopWidgets();
    ~DesktopWidgets();
    // Not while the C# OneTaskBar.exe runs (it shows its own), unless `beside` (the probe).
    void Start(bool beside = false);
    // The widgets read their file and the wallpaper again.
    void Rebuild();
    void MaintainHost();
    void RefreshDisplays(bool force);
    // --panel-probe: each widget's picture as native-widget-<family>.png in `folder`; the count saved.
    int SavePictures(const std::wstring& folder) const;
    // The widget gallery (C# DesktopWidgetGallery); `anchor`: where the desktop menu was opened. False when widgets
    // cannot be changed now.
    bool OpenGallery(std::optional<POINT> anchor = std::nullopt);
    // --panel-probe: the gallery open (nothing is added).
    void ProbeGallery(bool open);
    // The settings page: "위젯 정리" and "기본 배치로 바꾸기" (DesktopWidgetLayouts.Default). False when nothing was saved.
    bool ArrangeNow(std::optional<std::wstring> monitor = std::nullopt);
    bool ResetDefault(std::optional<std::wstring> monitor = std::nullopt);
    // --panel-probe on a copy of the data: adds, resizes, drops, arranges and removes, a 1 or 0 per check.
    std::string EditTest();
    bool CheckDisplays();
    // --widgets-test on a copy of the data (WidgetChecks.cpp); `shootScreen` saves a picture of the screen.
    std::string Check(const std::wstring& folder, const std::function<void(const std::wstring&)>& shootScreen);
    void CheckLostTarget(auto& step);
    bool CheckDesktopChild(auto& step);
    // The search tile opens this (the native search panel).
    std::function<void()> openSearch;

    struct Widget;

private:
    bool retryHost = false;
    // WidgetPresent.cpp: Paint draws the card again, Present composes it, Animate runs its motion until it settles.
    void Paint(Widget& widget);
    void Present(Widget& widget);
    void Animate(Widget& widget);
    void Press(Widget& widget, bool down);
    void Click(Widget& widget, POINT at);
    void Act(int id);
    // WidgetSelection.cpp: a drag across the empty desktop (or Ctrl+click) picks widgets, which then move together.
    void WatchDesktop();
    void StopWatching();
    void Marquee(POINT now);
    void EndMarquee();
    void Select(Widget& widget, bool selected);
    void ClearSelection();
    std::vector<Widget*> Selection() const;
    void DragGroup(Widget& grabbed, POINT corner, POINT pointer);
    void DropGroup();
    static LRESULT CALLBACK Watcher(HWND window, UINT message, WPARAM w, LPARAM l);
    // WidgetEditing.cpp: the default arrangement written to desktop-widgets.json, and one field of some rows.
    bool WriteDefault(int screen = -1);
    void SetRows(const std::vector<std::wstring>& ids, const char* field, const std::wstring& value);
    // WidgetEditing.cpp: moving, sizes, adding, tidying and removing (only while the C# app is not running).
    void RebuildSoon();
    void Forget();
    void Snap(const Widget& moved, float& x, float& y) const;
    void Move(Widget& widget, float x, float y);
    void Place(Widget& widget) const;
    // A drag: the widget's top left would be at `corner` (screen pixels); it goes to the monitor under the pointer.
    void DragTo(Widget& widget, POINT corner, POINT pointer);
    void Drop(Widget& widget);
    void SavePlaces(const std::vector<Widget*>& changed);
    void Arrange();
    void ArrangeScreen(int screen);
    void Menu(Widget& widget);
    void GroupMenu();
    void ChooseApp(const std::wstring& id);
    void Resize(const std::wstring& id, const std::wstring& family, const std::wstring& span);
    void Add(const std::wstring& family, const std::wstring& span, int screen, float nearX, float nearY);
    void ShowGallery(std::optional<POINT> anchor);
    void Remove(const std::wstring& id);
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);

    std::vector<std::unique_ptr<Widget>> widgets;
    std::vector<WidgetScreen> screens;
    std::unique_ptr<WidgetGallery> gallery;
    std::unique_ptr<AppPicker> picker;
    HWND watcher = nullptr;
    bool marquee = false, marqueeMoved = false;
    POINT marqueeStart{};
    std::set<std::wstring> chosen;  // selected ids, kept over a rebuild
    std::set<std::wstring> seen;    // ids already shown, which do not arrive again
    bool beside = false;
    bool assumeCovered = false;     // --widgets-test: measures the quiet cost of a covered desktop
    // WidgetMaterial: the 9.5 glass, or the user's own opacity and wallpaper blur.
    bool glass = true;
    float opacity = 1;
    int blurRadius = 26;
    std::unique_ptr<MediaSession> session;
    MediaSession::State media;

    void ReadWidgetProfile(auto& settings);
    bool PrepareScreenWidgets(HWND& view, auto& slot, auto& widget);
    void CreateWidgetSlot(auto& settings, HWND& view);
    static void HandleWidgetTimer(auto& widget);
    static void UpdateWidgetVisibility(HWND& window, auto& widget);
    static void HandleWidgetPointer(HWND& window, LPARAM& lParam, auto& widget);
    static void UpdateWidgetPress(HWND& window, auto& widget);
    static void HandleWidgetDrag(HWND& window, auto& widget);
    static void ReleaseWidgetPress(auto& widget);
    void RecordWidgetCost();
    void VerifySelection(auto& step, auto& pictures, auto& again, auto& apart);
    std::string CaptureWidgetPicker(const std::wstring& folder, auto& shootScreen, std::string& report);
    void CheckWidgetKinds(auto& step, auto& pictures, auto& again);
    bool VerifyWidgetScreens();
    void RecordDisplayFixture(auto& record, auto& b, auto& a);
    bool CheckMonitorSettings(auto& original, auto& places, bool& passed, auto& checks, auto& record, auto& b, auto& a,
        auto& prefs);
    void CheckDisplayStyles(auto& record, auto& a, auto& b, auto& prefs);
    void ApplyEditChoice(auto& widget, auto& kind, POINT& at, std::wstring& id, std::wstring& family, int& choice);
    void FindGalleryScreen();
    void CheckCreatedWidget(auto& step, auto& again, auto& area, auto& apart, auto& find, auto& row);
    void WriteDefaultSlot(int& screen, int& target, float& areaHeight, auto& layout, float& top, float& left,
        std::wstring& monitor, auto& rows);
    void SetWidgetCorners(auto& widget, auto& face, auto& context, float& width, float& height, float& radius, D2D1_RECT_F& card,
        D2D1_POINT_2F& centre, bool& fluid);
    void ApplyWidgetEffect(auto& widget, auto& screen, auto& wallpaper, auto& context, float& blur);
    void DrawWidgetShadow(auto& context, auto& tile, SYSTEMTIME& now, auto& scheme);
    void FillWidgetBackground(auto& widget, const bool& glass, float& width, float& height, float& radius, D2D1_RECT_F& card,
        auto& context);
    void PrepareDrawingContext(auto& widget, float& scale, float& width, float& height, auto& context, float& radius, D2D1_RECT_F& card,
        auto& paintBase, auto& signature);
    bool DrawWidgetHeader(auto& widget, float& scale);
    void DrawSelectionState(auto& tile, auto& picked, auto& kind, auto& top, auto& bottom);
    void DrawWidgetContent(auto& widget, float& width, float& height, auto& context, auto& tile, SYSTEMTIME& now, bool& coloured,
        auto& tint, bool& navy);
    void DrawCardHitArea(D2D1_RECT_F& card, auto& context);
    void DrawLiftFilm(float& width, float& height, D2D1_RECT_F& card, auto& tint, auto& context);
    void DrawWallpaperLayer(auto& widget, auto& screen, float& scale, const int& blurRadius, auto& wallpaper, auto& context);
    bool DrawWidgetFace(auto& widget, float& scale, float& width, float& height);
    void DrawSelectionOutline(const bool& glass, const float& opacity, float& width, float& height, D2D1_RECT_F& card, auto& top,
        auto& bottom, auto& context);
    void MoveSelectedWidgets(auto& grabbed, int& target, auto& screen, auto& group, float& x, float& y);
    static std::optional<LRESULT> HandleWidgetEvents(UINT& message, HWND& window, WPARAM& wParam, auto& widget);
    void PaintWidgetMaterial(auto& widget, const bool& glass, const float& opacity, float& width, float& height, float& radius,
        D2D1_RECT_F& card, bool& coloured, auto& top, auto& bottom, auto& tint, bool& navy, auto& context);
    void PaintWidgetLayers(auto& widget, auto& screen, float& scale, const bool& glass, const float& opacity,
        const int& blurRadius, auto& wallpaper, float& width, float& height, auto& context, auto& tile, float& radius,
        D2D1_RECT_F& card, SYSTEMTIME& now);
};

}  // namespace otb
