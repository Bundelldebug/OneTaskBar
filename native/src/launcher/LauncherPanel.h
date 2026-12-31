#pragma once
#include <optional>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "gfx/Surface.h"
#include "launcher/FluidUnfold.h"
#include "ui/Motion.h"
#include "ui/CompanionMotion.h"

namespace otb {
namespace access {
struct Part;
}
class TopBar;
class Dock;

// What the C# glass panels share: a glass window above the dock, Motion.Button on its buttons, dismissal by a press
// outside, by losing activation or by Escape. The glass (blur, tint, rim) is its own layer, so it stays where it is
// while the content moves, as the WPF Surface stays while its child animates.
// Two ways in and out, as GlassWindow.Pop / Hide:
// - Launcher (Start, all apps, search): LauncherMotion: the glass is there at once; the content rises 7 DIP from .985
//   and fades in from 15 % over 280 / 200 ms, and sinks back out in 160 ms.
// - Appear (quick settings and the notification centre in UI 9.5): PanelMorph.Appear: the glass grows from 3 % in at
//   the sides and 8 % lower at the top to its place in 230 ms (spring .88) while it fades in (to full at 70 %), and the
//   content fades in from 5 % growing from .975; out it is Motion.Launcher: the content shrinks to .985, sinks 12 DIP
//   and fades in 145 ms, then the window goes.
class LauncherPanel {
public:
    // - Rise (Motion.Launcher: the notification centre, calendar and quick settings pages, and quick settings itself
    //   before 9.5): the content grows from .965 about its bottom, 12 DIP up in 340 ms and fades in from 12 % in 135 ms;
    //   in 9.5 its rows follow one after another (Motion.Reveal). Out is Appear's way out.
    enum class Style { Launcher, Appear, Rise };
    LauncherPanel(const wchar_t* title, float radius, Style style = Style::Launcher);
    virtual ~LauncherPanel();
    static bool CheckLoading();
    static bool CheckReferenceMotion();

    void Toggle();
    void Open();
    void Close();
    void CloseHoverPreview(){Close();seamHoverReturn=seamActive&&closing;}
    bool openWithoutFocus=false;
    // Gone at once, without the closing motion (another panel takes its place).
    void HideNow();
    void SetUpperFullscreenScene(float opacity, bool interactive, bool parked);
    // PanelMorph.Replace: this panel takes over from `old` (quick settings and its pages): the glass springs from old's
    // outline to its own in 320 ms (spring .88) while the content fades in from 32 %, and old's content stays above it,
    // fading out and shrinking 3.5 % over the first half, without its glass. Falls back to Open when the outlines
    // differ other than in height above.
    void OpenReplacing(LauncherPanel& old);
    void OpenAtActivity(const Bud& source);
    bool Visible() const { return surface.Visible() && !closing && fade < 0; }
    HWND Handle() const { return surface.Handle(); }
    // The panel's own size in DIPs, for one that takes its place.
    D2D1_SIZE_F Extent() const { return D2D1::SizeF(width, height); }
    bool VisibleFootprint(RECT& rect) const;
    bool VisibleAt(POINT at) const{return surface.ElasticContains(at);}
    // Points the owner treats as its own (the dock button that opens it), so pressing them does not count as outside.
    void SetOwnedArea(std::function<bool(POINT)> owned) { ownedArea = std::move(owned); }
    // a button the panel lines up with (its left edge) instead of the centre — the start button when the apps sit
    // at the left. False from the function keeps the centre.
    std::function<bool(RECT&)> leftAnchor;
    // The next opening hangs under the top status bar: 1 at its left end, 2 at its right (8 DIP in, 4 under).
    void FromTop(int side) { fixedNext={}; dockStatusNext={}; topNext = side; statusButtonNext = {}; statusSpringNext = false; sourcePending = true; }
    void FromStatusButton(const RECT& button) { fixedNext={}; dockStatusNext={}; topNext = 2; statusButtonNext = button; statusSpringNext = false; sourcePending = true; }
    void FromStatusCapsule(const RECT& button) { FromStatusButton(button); statusSpringNext = true; }
    // Takes over the pressed segment of a grouped upper control; no legacy/bottom entry gets this route.
    void FromFixedCapsule(TopBar& bar,int id,const RECT& screen,bool speakerHover=false);
    void FromDockStatus(Dock& dock);
    // A second area (the top bar) whose presses do not count as outside.
    static inline std::function<bool(POINT)> barArea;
    // The Fluid UI: the dock part this panel unfolds from. `holder` identifies the panel to the dock; returns false when
    // there is none now (the panel then comes out of a drop on the bar's edge).
    void SetBud(std::function<bool(const void* holder, Bud&)> plan) { budPlan = std::move(plan); }
    // --panel-probe: losing activation or a press elsewhere does not close panels (someone using the PC meanwhile would
    // spoil the shots).
    static void KeepOnDeactivate(bool keep) { keepOnDeactivate = keep; }

protected:
    // Nonzero only for the opt-in companion upper panels; every legacy shell surface retains its usual motion.
    virtual const RECT* FolderOrigin() const { return nullptr; }
    virtual bool FromExpandedHome()const{return false;}
    virtual float CompanionAnchorWidth()const{return 0;}
    virtual void CompanionResumed(){}
    // Only an in-place replacement (the upper clock/calendar) owns its invoking face.
    // Other toolbar popovers remain separate surfaces hanging below their triggers.
    virtual bool EndsAtStatusRight()const{return false;}
    virtual bool OwnsStatusFace() const { return false; }
    bool IsOwnedStatusFace() const { return statusSpringActive && (OwnsStatusFace() || fixed.Live() || dockStatus.Live()); }
    bool TracksStatusFootprint() const { return IsOwnedStatusFace() || (statusSpringActive && FromExpandedHome()); }
    virtual void PaintBorrowedStatusInk(ID2D1DeviceContext*, const D2D1_RECT_F&, float, float) const {}
    virtual void StatusFaceVisible(const RECT&, const RECT&) {}
    bool FromActivity() const { return activitySource; }
    HMONITOR PlacementMonitor() const;
    static constexpr int kNone = -1;

    // Called before opening: read what the panel shows.
    virtual void Load() {}
    // The preferred size in DIPs; the placement clamps it to the screen.
    virtual D2D1_SIZE_F Preferred() = 0;
    // Where the panel goes, in DIPs of the monitor, given its size: by default LauncherPlacement.Fit (centred above
    // the dock band). `work` is the monitor's work area in the same DIPs.
    virtual D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work);
    // Whether the place for a bottom dock is mirrored for a dock at the top (not for panels placed beside another).
    virtual bool Mirrors() const { return true; }
    // Draws the content over the glass. Buttons go through Press so they react to the pointer.
    virtual void Content(ID2D1DeviceContext* context) = 0;
    // A button was clicked.
    virtual void Pressed(int id) = 0;
    virtual bool Enabled(int) const { return true; }
    // Ids that take clicks but have no Motion.Button (a text field).
    virtual bool Plain(int) const { return false; }
    // Escape: return true when the panel used it for something else than closing.
    virtual bool Back() { return false; }
    // The panel is closing or being hidden (a field that has the keyboard commits).
    virtual void Leaving() {}
    // A panel that keeps PanelMaterial's plain dark glass under the Fluid light (the notification centre).
    virtual bool PlainTint() const { return false; }
    // A panel with its own solid surface instead of the glass tint and rim (the sound page): true with its colour.
    virtual bool SolidPlate(D2D1_COLOR_F&) const { return false; }
    // A tint the user set for this panel (StartMaterialCustom), drawn instead of the glass.
    virtual bool TunedPlate(ID2D1DeviceContext*, const D2D1_RECT_F&, float) const { return false; }
    // False: no live blur behind (a tuned material without it).
    virtual bool Blurred() const { return true; }
    virtual float BackdropBlur() const { return -1; }
    virtual void Wheel(int) {}
    virtual input::TouchScroll TouchScrolling() const { return directPointer ? input::TouchScroll::None : input::TouchScroll::Pixels; }
    // A right click on a button or spot (its context menu).
    virtual void Context(int) {}
    virtual bool Extra(UINT, WPARAM, LPARAM, LRESULT&) { return false; }
    // Pointer messages (DIPs in the window) before the buttons see them; true when the panel used it (a slider drag).
    virtual bool Pointer(UINT, float, float) { return false; }

    void Render();
    bool Reference95() const;
    // The Finder and the app list keep their original look outside the Dex desktop style; the reference sheets are Dex only.
    bool DexReference() const;
    virtual float Density() const { return 1.f; }
    float AvailableHeight() const { return availableHeight; }
    bool HasLoadingClock() const;
    // The unfold's wavefront: the content masked behind it and the band of light over it (C# ShowContent, FluidFlare).
    // The lights of a panel that has just opened, over its glass (C# GlassLens).
    void Lights(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float corner);
    bool StepLights(double seconds);
    // A button: registered for hit testing and drawn with its Motion.Button scale and opacity. `face`: the corner of its
    // own outlined face; only such a button is made by the Fluid ring (-1: bare words or a glyph, which just come in).
    void Press(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& rect, const std::function<void()>& body, float face = -1);
    // The turn of an element at `rect`: the farther from where the ring began, the later.
    float Turn(const D2D1_RECT_F& rect);
    // The ring of this panel begins at its top, not at the dock it came from (notification centre, quick settings).
    virtual bool RingFromTop() const { return false; }
    // Motion.Reveal: a top-level row of the content; while a Rise opening reveals them, row `index` waits 70 + 28 * index
    // ms, then fades in rising 9 DIP over 230 ms.
    void RevealRow(ID2D1DeviceContext* context, int index, const std::function<void()>& body);
    // Seconds since a Fluid unfold's content began to arrive: negative before it, large once everything is in.
    double Arrived() const { return !budded || closing || arriving == -2 ? 100 : arriving < 0 ? -1 : arriving; }
    // The Fluid UI's ring waits in the membrane while FluidLoading() and then becomes the outline of the element
    // OrbTarget gives (window DIPs, its corner); without one it runs out into the panel's own edge.
    virtual bool OrbTarget(D2D1_RECT_F&, float&) const { return false; }
    // Search bar rectangle in panel-local DIPs, used for smooth shared-element morphing between Start, Apps and Search.
    virtual bool SharedSearchBar(D2D1_RECT_F&) const { return false; }
    // Draws that field at `box` while it travels between two panels; the panel leaves it out of its content meanwhile.
    virtual void DrawSharedBar(ID2D1DeviceContext*, const D2D1_RECT_F&) {}
    bool BarCarried() const { return barGiven || (budded && sheetMorphOnly && unfold && unfold->hasSearchBar && !closing); }
    bool MorphedFromSheet() const { return bud.sheet; }
    virtual bool FluidLoading() const { return false; }
    // Something is being waited for again (a new scan).
    void RestartOrb();
    // Fluid: the ring makes every button of a panel one after another. False for a panel that names its own elements
    // with Element() and their turns.
    virtual bool AutoElements() const { return true; }
    // The ring's frame stays round OrbTarget's element after the arrival, and goes over to the next one when FocusKey
    // changes (another output device, another app's volume).
    virtual bool KeepsFocus() const { return false; }
    // The window when what is drawn in `box` shows as it is: nothing of the panel's own motion, focus frame or key
    // names lies over it (MediaCard::Hooks::over).
    Surface* Unveiled(const D2D1_RECT_F& box);
    virtual int FocusKey() const { return 0; }
    // The content is a new one (another list in the same panel): the ring makes it again, starting at `from`.
    void Recreate(D2D1_POINT_2F from);
    // Where the last button was pressed, in the panel's DIPs (its bottom centre when that was elsewhere).
    D2D1_POINT_2F PressedPoint() const;
    // One element of such a panel: the first grows out of the ring, each later one buds off the nearest earlier one on a
    // liquid thread, as a glass outline its content then fills. The rim of light stays round it.
    void Element(ID2D1DeviceContext* context, float order, const D2D1_RECT_F& rect, float corner, const std::function<void()>& body, bool keepRim = true);
    // An element without an outline of its own (bare glyph keys): its content only comes in with the others.
    void Bare(ID2D1DeviceContext* context, float order, const D2D1_RECT_F& rect, const std::function<void()>& body);
    // A plain hit area (no motion).
    void Spot(int id, const D2D1_RECT_F& rect) { spots.push_back(SpotRect{rect, id}); }
    // For screen readers: a name where what is drawn there does not say it, and whether a button is a switch and on.
    virtual std::wstring SpotName(int) const { return {}; }
    virtual std::optional<bool> Switched(int) const { return std::nullopt; }
    // What a scrolled list draws outside its view takes no clicks: cuts the hit areas added since `from` to `view`.
    void ClipSpots(size_t from, const D2D1_RECT_F& view);
    size_t SpotCount() const { return spots.size(); }
    bool Keyed() const { return keyed != kNone; }
    void ResetPresses() { presses.clear(); hover = down = kNone; }
    // While set, Press only draws (a tile in quick settings' edit mode takes no clicks).
    bool inert = false;
    // Size and place again (the content's height changed).
    void Replace();
    // Replace without the drawing, for a motion that draws once a frame itself.
    void PlaceAgain();
    // Several motions, a press and the media wave of one panel move together: while anything moves the panel is drawn once,
    // at the frame's end, for all of them.
    void RenderSoon();
    char drawSoon = 0;  // its frame clock key

    Surface surface;
    float width = 0, height = 0, radius;
    int PressedId() const { return down; }
    int Hovered() const { return hover; }
    // The panel's top inside its window: above it is room for a taller outline the panel took over (OpenReplacing).
    float originY = 0;
    float frameHeight = 0;  // the window's height in DIPs (the panel plus the room above it)
    static inline bool keepOnDeactivate = false;

private:
    void DrawPress(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& rect, const std::function<void()>& body, float face);
    static constexpr UINT_PTR kArtworkTimer = 0x4F544249;
    static constexpr UINT_PTR kIconRetryTimer = 0x4F54424A;
    bool artworkPending = false;
    bool iconRetryPending = false;
    static constexpr UINT_PTR kDrawingTimer = 0x4F544252;
    void DeferDrawingRetirement();
    void RetireDrawing();
    struct FixedRoute { TopBar* bar=nullptr; int id=0; std::weak_ptr<int> life; bool speakerHover=false; bool Live()const{return bar&&!life.expired();} } fixed,fixedNext;
    struct DockStatusRoute {Dock* dock=nullptr;std::weak_ptr<int> life;bool Live() const{return dock&&!life.expired();}} dockStatus,dockStatusNext;
    void PresentStatusFace(const RECT& footprint);
    bool fixedReturnPressed=false;
    bool directPointer = false;
    struct SpotRect {
        D2D1_RECT_F rect;
        int id;
    };
    void Place();
    // The Fluid arrival: begins at Open, steps in StepMotion and ends (or is dropped) here.
    void BeginUnfold();
    void CarrySearchBar();
    void ClearOwnMotion();
    void CloseStatusFace();
    void OpenFromStatusOf(LauncherPanel& old);
    void TakeSearchBarOf(LauncherPanel& old);
    void PlaceWindow(const MONITORINFO& info, float scale, D2D1_POINT_2F at, float windowTop, float tall);
    void LogOpening(ULONGLONG began, ULONGLONG stillFrom, ULONGLONG drawFrom, ULONGLONG showFrom) const;
    void HideOutlineSoon();
    bool StepUnfold(double seconds);
    void ShowUnfoldFrame();
    void EndUnfold(bool release);
    void ReleaseActivity();
    D2D1_POINT_2F ActivityPosition(const MONITORINFO& info);
    bool activitySource = false;
    void PoseActivityContent();
    D2D1_RECT_F activityContentPose{};
    Bud activityBud;
    // The Fluid UI's readability step for the panel at its place; true when it changed.
    bool Read(bool fresh, const double* around = nullptr);  // `around`: already looked at
    void DrawGlass(const D2D1_RECT_F& shape, float corner = -1);
    void Motion(float opacity, float scale, float originX, float originYFraction, float shift);
    void FadeAway();
    // While a sheet takes another panel's outline over, that panel's fading content is cut by the moving outline.
    void ClipLeaving();
    LauncherPanel* leaving = nullptr;
    std::weak_ptr<int> leavingLife;
    std::shared_ptr<int> life = std::make_shared<int>(0);
    void Animate();
    bool StepMotion(double seconds);
    void BeginReference(bool reopening);
    bool StepReference(double seconds);
    void DrawReferencePose();
    bool reference = false;
    Tween referencePhase;
    D2D1_RECT_F referenceShape{};
    int HitTest(float x, float y) const;
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    Style style;
    float availableHeight = 0;
    RECT morphFrom{};  // while opening in another panel's place: its outline
    std::vector<SpotRect> spots;
    std::map<int, ButtonPress> presses;
    int hover = kNone, down = kNone;
    // LauncherKeys.cpp: the button the keyboard is on, and what the buttons drew as their names.
    int keyed = kNone;
    bool keySwallowed = false, named = false;
    std::map<int, std::wstring> names;
    void OfferAccess();
    std::vector<access::Part> AccessParts();
    void MoveKeyed(bool back);
    bool KeyedMessage(UINT message, WPARAM key);
    void ForgetKeyed();
    void DrawKeyed(ID2D1DeviceContext* context);
    bool tracking = false, closing = false, sideCentered = false;
    companion_motion::Spring seamMotion;
    float seamPadding=0;
    bool seamActive=false,seamHoverReturn=false;
    RECT statusButton{},statusButtonNext{};
    Tween statusReveal;
    companion_motion::Spring statusMotion;
    D2D1_RECT_F statusPose{};
    bool statusActive = false, statusSpringActive = false, statusSpringNext = false;
    bool sourcePending = false, statusPainted = false;
    float statusPivot = .72f, statusAnchorX = 0;
    bool StepStatusMotion(double seconds);
    // Launcher: the content's motion. Appear: elapsed time of the opening or closing.
    Tween opacity, scale, shift;
    double appear = 1;  // 0..1 through the opening (Appear)
    double rise = -1;   // seconds into a Rise opening; -1 when it has finished
    bool rising = false;  // this opening is a Rise (Rise, or Appear before 9.5)
    double leave = -1;  // 0..1 through the closing (Appear); -1 when not closing
    // OpenReplacing: the outline it starts from (panel DIPs; set before Place) and whether this opening replaces;
    // FadeAway: 0..1 through the old panel's fading, -1 when not fading.
    D2D1_RECT_F replaceFrom{};
    bool replacePending = false, replacing = false;
    RECT replaceScreen{};
    RECT searchMorphFrom{};
    bool hasSearchMorph = false;
    bool sheetMorphOnly = false;
    HWND sheetUnder = nullptr;  // the panel this one replaces, while it opens
    bool barGiven = false;  // the field has gone over to the panel replacing this one
    bool sheetFromSolid = false;
    D2D1_COLOR_F sheetFromColour{};
    bool sheetOpened = false;  // this opening took another panel's outline over and has arrived
    double fade = -1;
    Com<IWICBitmap> rimStill;  // LiquidRefraction: the edge read from the screen before the panel appeared
    Com<ID2D1Bitmap> rimStillBitmap;
    Com<IWICBitmap> rimStillSource;
    ID2D1DeviceContext* rimStillContext = nullptr;
    int legibility = 0;      // readability::Level while the Fluid UI is chosen
    double brightness = -1;  // what it was read from
    RECT panelScreen{};      // the panel in screen pixels
    HHOOK outside = nullptr;
    std::function<bool(const void*, Bud&)> budPlan;
    std::unique_ptr<FluidUnfold> unfold;
    Bud bud;
    bool budded = false;    // this opening unfolds, and closing folds back
    static constexpr double kArrivalSeconds = 1.6;
    static constexpr double kSplitStart = .05, kSplitStep = .028, kSplitSeconds = .52;
    // A piece waits this long after the one it drips from, so the drops come one after another like a chain.
    static constexpr double kChainStep = .1, kChainLast = 1.0;
    std::map<float, D2D1_RECT_F> elements, lastElements;  // this draw's and the one before's
    std::map<float, double> starts, lastStarts;          // when each of them leaves its parent
    int pressOrder = 0;      // buttons seen in this draw, to keep their turns apart
    bool inElement = false;  // inside an element: its buttons are not elements of their own
    D2D1_POINT_2F ringStart{}, ringAt{};  // where the ring began and where it is (window DIPs)
    bool ringActive = false, orbTucked = false;
    D2D1_RECT_F focusBox{}, focusFrom{};
    float focusCorner = 0, focusFromCorner = 0;
    int focusKey = 0;
    double focusMove = -1;  // seconds into the ring going over to the next element
    static inline POINT pressedAt{};  // where the last button was pressed, on the screen
    void TrackFocus();
    double arriving = -1;  // the rows' clock after an unfold; -1 before it, -2 when done
    bool StepArrival(double seconds);
    static constexpr double kMorphSeconds = .36;
    double orbSpun = 0, orbMorph = -1;  // seconds waited; seconds into becoming the element
    void DrawOrb(ID2D1DeviceContext* context);
    double lit = -1;        // seconds since the opening lights began; -1 without them
    float litFrom = .5f;    // where along the bottom the glow blooms
    double bloom = -1;      // the position on the unfold's timeline while it moves; -1 at rest
    bool keepOnce = false;  // being replaced: losing activation must not close it with its own motion
    double folding = 0, foldFrom = 0, foldSpan = 0;  // the way back: elapsed, where it began, how long it takes
    std::function<bool(POINT)> ownedArea;
    int topNext = 0, topSide = 0;
    unsigned long long loadedAt = 0;  // when Load finished, for the opening's log line
    RECT TopPart() const;  // the place on the top bar a panel under it comes out of
    friend struct ReferenceUiChecks;

    void DrawTimedOrb(ID2D1DeviceContext*& context, const float& ring, float& turn, auto& frame);
    void CreateElementShape(ID2D1DeviceContext*& context, D2D1_RECT_F& parent, bool& fromRing, double& progress, float& drop,
        D2D1_RECT_F& shape, float& r);
    void ResolveElementRect(float& order, const D2D1_RECT_F& rect, D2D1_POINT_2F& to, D2D1_RECT_F& parent, bool& fromRing,
        float& nearest, float& parentOrder);
    void DrawElementHead(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, auto& run, float& turn, double& progress,
        D2D1_RECT_F& shape, float& r);
    void StartHeldMotion(bool& fromRing, float& parentOrder, double& begins);
    void ResolveParentBounds(const D2D1_RECT_F& rect, D2D1_POINT_2F& to, D2D1_RECT_F& parent, float& pw, float& ph,
        D2D1_POINT_2F& from, float& bead, D2D1_POINT_2F& start);
    bool SelectElementMotion(ID2D1DeviceContext*& context, float& order, auto& body, auto& run);
    bool PaintElementRim(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, float& corner, bool& keepRim,
        auto& run, float& turn, double& progress);
    bool HandlePanelRelease(UINT& message, LPARAM& lParam, float& scale);
    bool ResetPanelHover(LPARAM& lParam, float& scale);
    void AdvanceStatusMotion();
    void CheckPanelCursor();
    void CapturePanelPress();
    bool StopPanelTimers();
    bool ReleasePanelPress(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result, float& scale);
    bool RoutePanelMessage(UINT& message, LPARAM& lParam, float& scale);
    void DrawGlassShape(float& corner, D2D1_RECT_F& shape, const float& borrowed, ID2D1DeviceContext*& context);
    void BeginBudRing();
    void ReplacePanelBounds(auto& old);
    void StartPanelRise(bool& unfolds);
    void ReopenSurface(bool& reopening, const RECT& previousStatus, const bool& elastic, bool& unfolds);
    void PlacePanelSurface(bool& reopening, const bool& noActivate, ULONGLONG& began, const bool& elastic, bool& unfolds,
        ULONGLONG& stillFrom);
    bool RevealPanelSurface();
    void UpdateStatusButton(bool& reopening);
    void FoldToSource();
    void AnimatePanelClose();
    void HidePanelSurface(const bool& wasStatus);
    bool StepPanelRise(double& seconds);
    std::optional<bool> StepSurfaceMotion(double& seconds);
    void FindStatusAnchor(MONITORINFO& info, float& scale, float& sw, float& left, float& top, float& right, float& bottom,
        D2D1_RECT_F& work, D2D1_POINT_2F& at);
    void ResolveReplacementScreen(MONITORINFO& info, float& scale, D2D1_POINT_2F& at, float& windowTop, float& tall);
    void HoldPanelFoot(const MONITORINFO& info);
    void TrackPanelScreen(float& scale);
    void PlaceTallPanel(MONITORINFO& info, float& scale, D2D1_POINT_2F& at, float& windowTop, float& tall);
    void MirrorPanelFoot(float& sh, float& top, float& bottom, bool& mirrored);
    void FitPreferredBounds(float& scale, float& sw, D2D1_RECT_F& work);
    void ResolveButtonWorkArea(MONITORINFO& info, float& scale, float& sh, bool& mirrored, D2D1_RECT_F& work, D2D1_POINT_2F& at);
    void AimArrivalRing(double& seconds);
    static void CheckLoadingRing(auto& check);
    static bool ExerciseLoadingFixture();
    void ApplyParentShape(ID2D1DeviceContext*& context, float& order, const D2D1_RECT_F& rect, float& corner,
        bool& keepRim, auto& run, float& width, float& height);
    std::optional<bool> HandlePanelState(UINT& message, LPARAM& lParam, LRESULT& result, float& scale);
    std::optional<bool> HandlePanelHover(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result, float& scale);
    std::optional<bool> HandlePanelButtons(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result, float& scale);
};

}  // namespace otb
