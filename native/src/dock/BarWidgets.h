#pragma once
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
    void CloseForPeer();
    void SetUpperFullscreenPresentation(float opacity, bool interactive, bool parked);
    void ReflowFromTopPanel(const RECT& visible);
    std::function<void()> beforeStudioOpen;
    std::function<void(const RECT& source, const RECT& visible)> studioFootprintChanged;
    static std::wstring WorldCapsule(const std::wstring& key);
    // The bar moved, hid or came back.
    void Place(bool refreshMaterial = true);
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
    void DrawStudioPlate(bool refreshMaterial = true);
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
    bool ShapeCompactGlass();
    unsigned stripPlatePaints=0;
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
};

}  // namespace otb
