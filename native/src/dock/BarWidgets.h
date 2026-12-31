#pragma once
#include <optional>
#include <windows.h>

#include <deque>
#include <functional>
#include <memory>
#include <map>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "ui/Motion.h"
#include "ui/CompanionMotion.h"
#include "system/MediaSession.h"
#include "system/Weather.h"

namespace otb {
class Json;

// Oriel's bar widgets (tryoriel.app): small dark pills along the bottom dock (left of the status capsule) or the top
// status bar (right of the clock), each with one live reading. A press unfolds the pill into a card with more of it;
// a press on the card does its action, a press elsewhere or Escape folds it.
// Kinds (settings "BarWidgets" for the bottom dock, "TopBarWidgets" for the top bar; comma separated, in order):
//   system  CPU and memory use        weather  the weather widget's report (only when weather is set up)
//   battery the charge                 world    the time in BarWidgetZone (a Windows zone id, default UTC)
//   focus   a 25 minute focus session       media    current Windows media + play/pause
// Readings refresh every 2 s only while the strip shows; nothing runs while it is hidden.
class BarWidgets {
public:
    // `lane` gives the free part of the bar in screen pixels (left/right) and the band it sits in (top/bottom), and
    // whether this is the top bar (pills go from the left) or the dock (pills end at the right); false hides the strip.
    enum class Slot { Single, Left, Right };
    BarWidgets(bool topBar, std::function<bool(RECT& lane)> lane, Slot slot = Slot::Single);
    void PairWith(BarWidgets& other);
    std::function<void()> layoutEdited;  // persistent top placement changed (refresh visible settings, if any)
    ~BarWidgets();
    BarWidgets(const BarWidgets&) = delete;
    BarWidgets& operator=(const BarWidgets&) = delete;

    std::function<void()> openCalendar;
    std::function<const MediaSession::State&()> readMedia;
    std::function<void()> toggleMedia;
    // Settings changed: reads the list again and places the strip.
    void Reload();
    void MediaChanged();
    float MinimumLane() const { return kinds.empty() ? 0.f : kinds.size() == 1 ? 82.f : 132.f; }
    void LowerLaneChanged();
    void FollowCompanionLane(const RECT& fixedControls, const RECT& fixedDetail = {});
    bool CuratedStageChanged(const RECT& old, const RECT& next) const;
    void CloseForPeer();
    void SetUpperFullscreenPresentation(float opacity, bool interactive, bool parked);
    void ReflowFromTopPanel(const RECT& visible);
    std::function<void()> beforeStudioOpen;
    std::function<void(const RECT& source, const RECT& visible)> studioFootprintChanged;
    static std::wstring WorldCapsule(const std::wstring& key);
    // The bar moved, hid or came back.
    void Place();
    void Hide();
    HWND Handle() const { return strip.Handle(); }
    // --bar-widgets-test: a fixed reading for each kind and pictures of the strip and every card.
    static bool Check(std::string& report);
    static bool CheckPlacement(std::string& report);

private:
    struct Pill {
        std::string kind;
        float left = 0, width = 0, restLeft = 0;
        bool visible = true;
    };
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    bool CardMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Read();
    std::wstring PillText(const std::string& kind) const;
    const char* PillGlyph(const std::string& kind) const;
    void Measure();
    void Render();
    void DrawCompactFace(ID2D1DeviceContext*, size_t index, const Pill&, bool highlight = true);
    bool StripPaints(const Pill&) const;
    void OwnStudioSource(const std::string& kind);
    void Open(size_t index, const RECT* pressedSource = nullptr);
    void Fold();
    void RenderCard();
    void PressCard();
    const MediaSession::State& Media() const;
    static bool CheckLower(std::string& report);
    void PlaceCard(size_t index);
    RECT lastLowerLane{};
    bool Studio() const;
    bool Curated() const {return Studio() && slot!=Slot::Single;}
    float curatedFullWidth=0, curatedPriorityWidth=0;
    bool WithinStudio(POINT screen) const;
    void TrackStudio(POINT screen, ULONGLONG now);
    void StudioMotion(float value);
    void StudioContent(ID2D1DeviceContext*, const std::string& kind);
    bool StudioPress(float x, float y);
    bool ReadForecast(WeatherReport&) const;
    void SnapshotForecast();
    WeatherReport studioForecast{};
    std::wstring studioPlace,studioIssue;
    bool studioHasForecast=false;
    bool ReadWorld(SYSTEMTIME& local, double& difference) const;
    float StudioHeight(const std::string&) const;
    RECT studioAnchor{}, studioRestAnchor{}, studioBox{};
    double studioSeamProgress=0, studioRetargetProgress=1;
    std::map<std::string, float> studioRetargetFrom;
    std::string studioKind, studioSourceOwner;
    companion_motion::Pose studioPose{};
    float studioCompactOpacity=0, studioCardOpacity=0, studioCompactWidth=0;
    RECT RestAnchor(const Pill& pill) const;
    RECT studioLane{}, compactPlaced{}, studioFootprint{}, peerFootprint{}, peerSource{}, panelFootprint{}, fixedFootprint{}, fixedDetailFootprint{};
    bool studioRegion=false, studioLaneUnavailable=false;
    void PublishStudioFootprint();
    void ApplyStudioReflow();
    bool LayoutStudioStrip();
    void DrawStudioPlate();
    void ClearStudioFootprint();
    static constexpr float studioWidth = 292.f;
    float studioHeight = 200.f;
    int focusMinutes=25;
    bool preview=false, studioCard=false, awayRetraction=false;
    companion_motion::Spring studioSpring;
    float studioPad=0;
    ULONGLONG awaySince=0;
    const WeatherReport* probeWeather=nullptr;
    bool cardBelow = false;
    bool Step(double seconds);
    // The ink and the small motions (arrival, hover): stepped by one frame clock entry while any moves.
    void Animate();
    bool Glide(double seconds);
    void SampleInk();
    void UseInk(double luminance);
    D2D1_COLOR_F Ink(float alpha) const;
    D2D1_COLOR_F Ink(size_t index, float alpha) const;
    struct CompactInkSample { std::string kind; RECT area; double value; };
    RECT CompactInkArea(const Pill& pill) const;
    std::map<std::string, bool> compactDarkInk;

    bool top;
    Slot slot;
    BarWidgets* peer = nullptr;  // linked only for the optional two-sided companion strip
    std::wstring pressedId;
    POINT pressScreen{}, lastDrag{};
    RECT pressedCapsule{};
    bool haveDragPoint = false;
    bool dragging = false, physicalPress = false;
    std::unique_ptr<Surface> guide, dragGhost;
    RECT guideArea{};
    std::vector<float> clipLayout;
    void ShapeCompactGlass();
    static constexpr UINT_PTR kHover = 4;
    int guideMark = -3;
    int HitWidget(POINT screen) const;
    void WidgetClick(size_t index, const RECT* pressedSource = nullptr);
    bool DragMessage(UINT message, WPARAM w, LPARAM l);
    void TrackDrag(POINT screen);
    void EndDrag(POINT screen, bool commit);
    void CancelDrag();
    void ShowGuide(const RECT& area, int mark);
    void ClearGuide();
    bool DropPosition(POINT screen, std::wstring& before, int& marker) const;
    size_t pageOffset = 0, shownOnPage = 0, overflow = 0;
    void ChangePage(int direction);
    std::function<bool(RECT&)> lane;
    Surface strip, card;
    std::vector<std::string> kinds;
    std::vector<Pill> pills;
    float height = 30, total = 0;
    int hovered = -1, opened = -1;
    // readings
    double cpu = 0, memory = 0, memoryUsedGb = 0, memoryTotalGb = 0;
    std::deque<double> cpuHistory;
    ULONGLONG lastIdle = 0, lastKernel = 0, lastUser = 0;
    int battery = -1, batteryMinutes = -1;
    ULONGLONG diskChecked = 0, diskFree = 0, diskTotal = 0;
    bool charging = false;
    Com<ID2D1Bitmap> mediaCoverBitmap;
    Com<IWICBitmapSource> mediaCoverSource;
    ID2D1DeviceContext* mediaCoverContext = nullptr;
    std::wstring zone, zoneLabel;
    bool probe = false;
    bool upperParked = false, upperInteractive = true;
    RECT placed{};
    Tween unfold;
    bool folding = false;
    // DockAdaptiveInk as on the dock's own pieces: dark words over a light backdrop, white over a dark one, eased.
    Tween inkDark, arrive;
    std::vector<Tween> hover;
    bool darkInk = false, inkKnown = false, inkBusy = false;

    void ShapeGlassFringe(auto& region);
    void TrackWidgetLane(POINT& cursor);
    void SaveDragOrder(auto& move);
    bool HandleStripDrag(UINT& msg, WPARAM& wParam, LPARAM& lParam);
    void PushNeighborPills(const float& scale, const bool& own, const RECT& obstacle, auto& isSource,
        auto& onLeft, auto& positions);
    auto PackAvailableSpans(const float& scale, const RECT& obstacle, auto& isSource, auto& onLeft,
        auto& positions, auto& allowed, const float& margin, bool& backward);
    void ApplyPillPositions(const float& scale, const RECT& obstacle, auto& isSource, auto& onLeft,
        auto& positions, auto& fits, auto& shown);
    bool ClipOverflowPills(const float& scale, auto& positions, bool& repack, auto& shown);
    void SplitAllowedSpan(auto& allowed, const RECT& rect, float& padding);
    void ChoosePackingDirection(const float& scale, const RECT& obstacle, auto& isSource, auto& onLeft,
        auto& positions, auto& allowed, const float& margin, auto& shown);
    void SubtractFixedControls(const RECT& obstacle, auto& allowed, const float& margin);
    void PlaceRestingPills(const float& scale, const bool& own, const RECT& obstacle, auto& isSource,
        auto& onLeft, auto& positions);
    void DrawStudioLayer(const std::string& kind, ID2D1DeviceContext*& context);
    void DrawCpuHistory(ID2D1DeviceContext*& context);
    void DrawCardMedia(ID2D1DeviceContext*& context, const D2D1_RECT_F& head, const D2D1_RECT_F& foot,
        auto& label);
    void DrawWeatherCard(ID2D1DeviceContext*& context, const D2D1_RECT_F& head, const D2D1_RECT_F& big,
        const D2D1_RECT_F& line, const D2D1_RECT_F& foot, auto& text, auto& label);
    void DrawFocusCard(ID2D1DeviceContext*& context, const D2D1_RECT_F& head, const D2D1_RECT_F& big,
        const D2D1_RECT_F& line, const D2D1_RECT_F& foot, auto& label);
    void DrawBatteryCard(ID2D1DeviceContext*& context, const D2D1_RECT_F& head, const D2D1_RECT_F& big,
        const D2D1_RECT_F& line, const D2D1_RECT_F& foot, auto& text, auto& label);
    void DrawWorldCard(const D2D1_RECT_F& head, const D2D1_RECT_F& big, const D2D1_RECT_F& line,
        const D2D1_RECT_F& foot, auto& text, auto& label);
    void DrawCardContents(const std::string& kind, ID2D1DeviceContext*& context);
    void DrawReminderCard(const D2D1_RECT_F& head, const D2D1_RECT_F& big, const D2D1_RECT_F& line, const D2D1_RECT_F& foot, auto& label);
    static void CheckWorldRate(auto& expect, auto& topBar, auto& captured, auto& stripSource, auto& weatherSource);
    static void CheckWorldColor(auto& expect, auto& topBar, auto& settleUpper, auto& choose);
    static void CheckWorldLayout(auto& expect, auto& topBar, auto& captured);
    static void CheckSystemStrip(auto& expect, RECT& work, RECT& laneRect, auto& bar, auto& sample, int& actions,
        auto& pump);
    static void CheckNeighborMotion(auto& expect, auto& topBar);
    static void CheckRetraction(auto& expect, auto& topBar, auto& it, const double& rate, auto& phaseImage);
    static void CaptureStudioCrest(auto& expect, auto& topBar, auto& it);
    static void PumpWidgetFrames(DWORD& milliseconds);
    static void CheckWidgetKinds(auto& expect);
    static void CheckFocusCard(auto& expect, auto& topBar);
    static void CheckRestingStrip(auto& expect, auto& topBar, auto& weatherPill);
    static bool FinishWidgetReport(std::string& report, std::string& out, bool& passed, auto& expect, auto& bar);
    static void CheckUpperMedia(auto& expect, RECT& work, auto& sample, auto& pump, RECT& upper, auto& topBar);
    static void CheckLowerSystem(auto& expect, RECT& laneRect, auto& bar, auto& sample, int& actions);
    static void CheckSystemCard(auto& expect, auto& topBar);
    void ReadSystemPower();
    std::wstring FormatStorageUsage(const std::string& kind) const;
    void HideInactiveStrip();
    void FitVisiblePills(const float& room);
    void FindFreeLane(RECT& free, const float& scale);
    void DrawSystemPill(ID2D1DeviceContext*& context, auto& pill, auto& tone);
    bool UpdatePillAnimation(LPARAM& lParam);
    bool CheckCardPointer();
    void SelectWidgetSample(auto& samples);
    bool BeginWidgetPress();
    bool SetWidgetSamples(WPARAM& wParam, LPARAM& lParam);
    bool EndWidgetHover();
    bool HitTestPills(LPARAM& lParam);
    void PositionStudioCard(const std::string& kind, const bool& same, const bool& reverse);
    void MeasureStudioLane(size_t& index, const float& scale, const int& w, const int& pillCentre, const int& gap,
        int& shownWidth, int& x);
    void PlaceStudioBounds(size_t& index, const std::string& kind, const RECT& pressed);
    void FitStudioHost(const RECT& screen, int w, int h, int y, int shownWidth, int padding, int& x, int& hostLeft, int& hostRight);
    void RetargetStudioPill(const std::string& kind);
    void RememberStudioAnchor(size_t& index);
    void StartStudioMotion(size_t& index);
    void DrawStudioForecast(ID2D1DeviceContext*& ctx, auto& canvas, const float& width, auto& translate, auto& forecast);
    void DrawStudioHistory(auto& canvas, const float& width, auto& translate, auto& row);
    void DrawStudioFocus(auto& canvas, const float& width, auto& translate, auto& hero, auto& f, bool& active);
    void DrawStudioNames(auto& canvas, const float& height, const float& width, bool& active);
    bool DrawStudioBattery(auto& canvas, const float& width, auto& translate, auto& row, bool& valid, bool& disk, double& n);
    bool HandleStudioAction(float& x, float& y, const std::string& kind);
    bool PressStudioFocus(float x, float y);
    bool PressStudioAiUsage(float y);
    bool PressStudioReminder(float y);
    static void CheckLowerDock(auto& expect, RECT& intersection);
    static bool CheckLowerPager(bool& ok, auto& expect, RECT& intersection, Json& original);
    static void CheckLowerLane(auto& expect, RECT& lane, RECT& intersection);
    static bool SendWidgetPointer(auto& lower, auto& location, const HWND& widget, auto& send, const char*& kind,
        POINT& target, UINT& cancel);
    static bool CheckOverflowPage(bool& passed, auto& expect, RECT& controlsLane, auto& lower, auto& saved,
        auto& upperUnchanged, auto& location, const HWND& widget, auto& send, int& edits, const int& afterReorder);
    static void SetLowerFixture(auto& controls);
    static void CheckClickThreshold(auto& expect, auto& lower, auto& saved, auto& upperUnchanged, auto& changeMaster,
        auto& send, POINT& focus);
    static void CheckWorldReorder(auto& expect, auto& lower, auto& saved, auto& upperUnchanged, const HWND& widget,
        POINT& focus, auto& drag);
    static bool CheckMasterSwitch(auto& expect, auto& lower, auto& saved, auto& upperUnchanged, auto& changeMaster,
        const HWND& widget, auto& send, POINT& focus, POINT& world);
    static bool CheckWorldAndUptime(auto& expect, RECT& controlsLane, auto& lower, auto& saved, auto& upperUnchanged,
        auto& location, const HWND& widget, POINT& world, auto& drag, int& edits, const int& afterReorder);
    static void CheckWorldReversal(auto& check, auto& world);
    static void PrepareWorldFixture(auto& check, auto& fixture, MONITORINFO& display, const LONG& top);
    static void CheckFocusRegion(auto& check, auto& left, const RECT& first, const RECT& last, auto& x);
    static void CheckBilateralPills(std::string& report, auto& check, auto& left, int& saves, auto& current,
        const LONG& inset);
    static void CheckWeatherPlacement(auto& check, auto& left, auto& right, auto& current, const double& pace,
        const RECT& stableWeather, const RECT& stableSystem, auto& click, const RECT& shifted);
    static void CheckFixedDrag(std::string& report, auto& check, RECT& l, auto& left, auto& right, int& saves,
        auto& send, auto& current, const POINT& from, const POINT& distant);
    static void CheckWorldOrder(auto& check, auto& left, const double& pace, const RECT& stableWeather);
    static void CheckWeatherShift(auto& check, auto& left, auto& right, auto& send, auto& current);
    static void CheckMonitorPlacement(std::string& report, auto& check, auto& fixture);
    static void CheckCuratedLanes(auto& check, const BarWidgets& left, const BarWidgets& right);
    static void CheckWorldFocus(auto& check);
    static void CheckWeatherPills(auto& expect, auto& pump, auto& topBar, auto& captured, const RECT& region);
    static void CheckSystemPills(auto& expect, RECT& work, RECT& upper, auto& topBar);
    static void CheckForecast(auto& expect, WeatherReport& forecast);
    static void CheckUpperWidgetStudio(auto& expect, auto& work, auto& pump, auto& upper, auto& topBar);
    std::optional<bool> DispatchStripEvents(UINT& message, WPARAM& wParam, LPARAM& lParam);
    void DrawStudioClock(ID2D1DeviceContext*& ctx, auto& canvas, const float& width, auto& translate, SYSTEMTIME& st,
        double& diff);
    void DrawStudioTimer(auto& canvas, const float& width, auto& translate, auto& hero, auto& row);
    void DrawStudioDetails(ID2D1DeviceContext*& ctx, const std::string& kind, auto& canvas, const float& w,
        const float& height, auto& translate);
    void DrawStudioAiUsage(ID2D1DeviceContext* ctx, auto& canvas, float w, auto& translate);
    void DrawStudioReminders(ID2D1DeviceContext* ctx, auto& canvas, float w, auto& translate);
    void DrawStudioMedia(ID2D1DeviceContext* ctx, auto& canvas, float w, auto& translate);
    static bool ExerciseLowerWidgets(bool& passed, auto& expect, auto& lowerKey, RECT& controlsLane, auto& lower,
        auto& originalOrder, auto& saved, auto& upperUnchanged, auto& changeMaster);
    static bool CheckLowerControls(bool& ok, auto& expect, Json& original);
};

}  // namespace otb
