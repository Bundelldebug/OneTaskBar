#pragma once
#include <optional>
#include <windows.h>

#include <functional>
#include <array>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/Com.h"
#include "ui/CompanionMotion.h"
#include "ui/Motion.h"
#include "gfx/Surface.h"
#include "system/MediaSession.h"
#include "system/NotificationFeed.h"
#include "launcher/NoticeCardLook.h"
#include "system/WifiWatcher.h"
#include "system/Radios.h"
#include "ui/BatteryPill.h"
#include "dock/CompanionHomeId.h"
#include "dock/PinnedTrayView.h"
#include "shell/Pins.h"
#include "launcher/FluidUnfold.h"
#include "activity/Activities.h"
#include "ui/CompanionFeed.h"
#include "dock/HomeActivityStack.h"
#include "dock/CompanionSourceOrder.h"
#include "dock/CompactMediaSpace.h"
#include "dock/InlineNotice.h"
#include <array>

namespace otb {

class LauncherPanel;
class AudioWatcher;
class Brightness;
class MediaDrop;
class LiveActivityDrop;

// The top status bar (C# TopStatusBar with the row it uses by default): two transparent pieces in a 26 DIP band along
// the top, so the middle stays free. Left: the time and date (the calendar). Right: the playing media chip, screen
// capture, the input language, the apps with notifications (the notification centre), the tray chevron and the network,
// sound and battery capsule (quick settings). Text is light or dark by the wallpaper behind the band. In replace mode
// the band is reserved as an appbar.
class TopBar {
public:
    explicit TopBar(bool reserve, std::function<int(bool& connected)> powerReader = {});
    ~TopBar();
    TopBar(const TopBar&) = delete;
    TopBar& operator=(const TopBar&) = delete;

    std::function<void()> openCalendar, openNotices, openQuick, openTray, openSound, openFullscreen, openApps;
    // The painted companion clock can move while Home opens. Send its current physical rectangle, not its configured lane.
    std::function<void(const RECT&)> openCalendarFromCapsule;
    std::function<void()> retireCalendarFace;
    std::function<void(const RECT&,const RECT&)> calendarFootprintChanged;
    void SetCalendarSourceHidden(bool hidden);
    bool CalendarSourceHidden()const { return calendarSourceHidden; }
    D2D1_COLOR_F CalendarSourceInk()const { return CompactDockInk(0); }
    void PaintCalendarSource(ID2D1DeviceContext*,float width) const;
    std::function<void(const Bud&)> openOutput;
    std::function<void(const std::vector<UINT32>&)> dismissHomeNotices;
    std::function<void()> clearHomeNotices;
    enum class CompanionPanel { Home, Calendar, Notifications, Quick, Clipboard, Output, Detail, Media, Widget, Finder };
    static constexpr int kCompanionClipboard = 9;
    std::weak_ptr<int> FixedLifetime()const{return fixedLife;}
    void ReflowFromFixed(LauncherPanel*,int,const RECT& source,const RECT& drawn);
    RECT FixedObstacle() const;
    bool FixedSourceSuppressed()const{return fixedSourceSuppressed;}
    void ActivateFixedSpeaker(){Press(7);}
    void PaintFixedInk(ID2D1DeviceContext*,int,D2D1_RECT_F,float,bool hot)const;
    std::function<void(const RECT&)> openCompanionClipboard, openCompanionOutput;
    bool CompanionOpeningFromHover() const { return companionOpeningFromHover; }
    std::function<void(CompanionPanel)> beforeCompanionOpen;
    std::function<bool(CompanionPanel)> companionPanelOpen;
    std::function<void(const RECT&)> companionExternalFootprint;
    void YieldCompanionPanels(CompanionPanel keep);
    std::function<void(const RECT&)> openUpperFinder;
    std::function<void()> retireUpperFinder;
    RECT UpperFinderBounds() const;
    HWND UpperFinderWindowForCheck()const{return finderWing?finderWing->Handle():nullptr;}
    void ReflowFromFinder(const RECT& drawn);
    void SetFinderPresence(float alpha,bool interactive);
    void PaintFinderInk(ID2D1DeviceContext*,D2D1_RECT_F,float alpha,float scale=1)const;
    void ReflowFromCalendar(const RECT& source,const RECT& visible);
    void ReflowFromHomeDetail(const RECT& visible);
    void ReflowFromStudio(bool rightWing, const RECT& visible);
    RECT CompanionButtonBounds(int id) const;
    // A press on the bar's pieces is not an outside press for the panels it opens.
    bool Contains(POINT screen) const;
    bool ShowInlineNotice(const NotificationFeed::Item&);
    std::function<void(const std::wstring&,UINT32)> openInlineNotice;
    bool CheckInlineLeaseExpiry(ULONGLONG now);
    void SetNotices(const std::vector<NotificationFeed::Item>& items);
    // Away while something covers the whole screen.
    void Conceal(bool away);
    void SetTraySuppressed(bool shown);
    void WatchFullscreenScene();
    void ObserveFullscreen(HWND front);
    std::function<void(float opacity,bool interactive,bool parked)> fullscreenPresentation;
    // The media card under the chip is open.
    bool CardOpen() const;
    // FullscreenBand: white ink on the black safe area, and the pieces brought above it.
    void OnBlack(bool black);
    void Raise();
    // The wallpaper or display changed.
    void Refresh();
    void ReloadHomePlayerMode();
    // --panel-probe: the sample track in the chip and its card.
    void ProbeMedia();
    void CloseMedia();
    HWND LeftWindow() const;
    std::function<void(const std::wstring&)> openHomeDetail;
    std::function<void(const std::wstring&)> invokeHomeQuickAction;
    std::function<companion_home::QuickSnapshot()> homeQuickSnapshot;
    void HoldCompactForDetail(bool owned){homeDetailOwnsSource=owned;if(!HomeInMotion() && !concealed)Layout();}
    RECT ExpandedHomeBounds()const{return HomeInMotion()?referenceHomeBounds:RECT{};}
    void RefreshCompanionOffsets(){UpdateCompanionOffsets();}
    void ReturnToCompanionHome(bool fromDetail=false){
        referenceIgnoreEscape=(GetAsyncKeyState(VK_ESCAPE)&0x8000)!=0;
        ShowReferenceHome(true,fromDetail);
    }
    bool CompanionWidgetLane(RECT& lane) const;
    RECT CompanionSlotBounds() const;
    // Visible physical screen coordinates for a panel's launch animation. Empty outside companion mode.
    RECT CompanionControlBounds(bool notifications) const;
    std::function<RECT(const RECT&)> placeCompanionDockStatus;
    std::function<RECT(bool)> companionDockControl;
    std::function<bool(POINT)> companionDockStatusHit;
    bool CompanionWorldLane(RECT& lane) const;
    std::function<void(const RECT& clock, const RECT& controls, const RECT& detail)> companionLaneGeometry;
    bool ActivityFlightTarget(const std::wstring& key, HMONITOR on, RECT& rect, HWND& owner) const;
    // The tray chevron in screen pixels.
    RECT TrayChevron() const;
    static float Height();
    static float PanelTop();
    static bool CheckFixedControls(std::string& report);
    static bool CheckPower();
    static bool CheckArtwork();
    static bool CheckSourceSatellites(std::string&);
    static bool CheckCompanion(std::string& report);
    static bool CheckFullscreenScene(std::string& report);
    static bool CheckOutput();
    static bool CheckLiveCards();
    void SetPinnedTray(std::shared_ptr<PinnedTraySource> source, std::function<void(const RECT&)> more = {});

private:
    // Timers of the glance's window: the rest before the home opens, the frames of a running bar in it.
    static constexpr UINT_PTR kGlanceRest = 81, kHomeLoading = 0x4149;
    friend class SearchPanel; // Owns the isolated Finder integration fixture.
    friend class NoticeBanners;
    friend class PinnedTrayChecks;
    struct Part {
        int id;
        float left, width;
    };
    void Layout();
    void RefreshFullscreenScene();
    void StopFullscreenHooks();
    void SetFullscreenScene(bool covered);
    void ApplyFullscreenScene(bool parked);
    bool StepFullscreenScene(double seconds);
    static void CALLBACK FullscreenEvent(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD);
    static constexpr UINT kFullscreenObserve = WM_APP + 196;
    HWINEVENTHOOK fullscreenFront = nullptr, fullscreenLocation = nullptr;
    companion_motion::Spring fullscreenMotion;
    bool fullscreenWatch = false, fullscreenQueued = false, fullscreenCovered = false,
         fullscreenTray = false, fullscreenInteractive = true;
    void DrawLeft();
    void LayoutReference(const RECT& monitor,const SYSTEMTIME& now);
    void DrawReferenceStatus();
    void DrawReferenceRight();
    void ReloadReferenceOptions();
    bool ReferenceHomeMessage(UINT message,WPARAM w,LPARAM l,LRESULT& result);
    bool HomeInMotion() const;
    bool HoverEnabled(CompanionPanel target) const;
    void ArmCompanionHover(HWND owner,int id);
    void CancelCompanionHover(HWND owner);
    bool InvokeCompanionHover(HWND owner);
    void UpdateCompanionOffsets();
    void ReserveFinder(RECT& center,const RECT& monitor,LONG gap,LONG gutter);
    void DrawFinderWing(bool repaintGlass=true);
    void ResetFinderWing();
    void AnimateFinder(bool down,bool hot);
    std::unique_ptr<Surface> finderWing;
    RECT finderSlot{},finderDrawn{};
    Tween finderZoom;
    bool finderHot=false,finderDown=false,finderInteractive=true;
    float finderPresence=1.f;
    void UpdateFixedWings();
    void RetireFixedFaces();
    void DrawFixedWing(size_t);
    bool FixedWingMessage(size_t,UINT,WPARAM,LPARAM,LRESULT&);
    struct FixedFace{int id=0;RECT source{},drawn{};};
    std::shared_ptr<int> fixedLife=std::make_shared<int>(0);
    std::map<LauncherPanel*,FixedFace> fixedFaces;
    std::array<std::unique_ptr<Surface>,3> fixedWings;
    bool fixedSourceSuppressed=false;
    int fixedPressed=0;
    RECT fixedGroupBase{},pressedFixedBounds{};int pressedFixedId=0;
    static constexpr UINT_PTR kCompanionHoverTimer = 95;
    HWND companionHoverHost = nullptr;
    int companionHoverId = 0;
    bool companionOpeningFromHover = false;
    RECT studioFootprints[2]{}, externalFootprint{}, externalSource{}, homeDetailFootprint{};
    bool companionClockClipped=false, companionControlsClipped=false;
    void ShowReferenceHome(bool open,bool immediate=false);
    void RetireHomeIntoDetail();
    bool homeDetailOwnsSource=false;
    double homeDetailFade=0;
    void DismissReferenceHome(bool escape,bool clicked,POINT pointer);
    void DrawReferenceHome();
    void PaintReferenceGlass(const D2D1_RECT_F& shape, float corner);
    void ShiftReferenceLanes(float delta);
    void LayoutGlance(const RECT& monitor);
    void DrawGlance();
    std::wstring GlanceCaption(const companion::Row&) const;
    void PaintGlanceFace(ID2D1DeviceContext*,const companion::Row&,const std::wstring&,float width,float alpha, bool dockFace = false);
    void ResetReferenceInteraction();
    bool GlanceMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    std::wstring ForegroundName();
    void PickGlance(int step);
    void AnimateGlance();
    void OpenGlance();
    void DrawRight();
    void Press(int id);
    bool Message(bool left, UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void ReadMedia();
    void ReadActivities();
    void AddActivities(float& x, float screenWidth);
    bool DrawActivityPart(ID2D1DeviceContext* context, const Part& part, float cy);
    bool PressActivity(int id);
    void HideActivities();
    void SampleInk();
    void UseInk(int side, double behind);
    D2D1_COLOR_F CompactDockInk(int piece, float alpha = 1.f) const;
    void Reserve(bool on);
    void RefreshPower(bool animate);
    void PlayCharge();
    void StopCharge();
    void PrepareArtwork(ID2D1DeviceContext* context);
    void ClearArtwork();
    // Each piece reads the wallpaper behind itself: 0 the left one, 1 the right one.
    D2D1_COLOR_F Ink(int side, float alpha = 1) const;
    bool Light(int side) const { return onBlack || lightText[side]; }

    std::unique_ptr<Surface> left, right, glance;
    home_stack::Stack homeStack;
    std::vector<home_stack::Spot> homeActivitySpots;
    std::wstring homeActivityPressed;
    int homeActionPressed=0;
    bool homeLargeCover=false;
    MediaSession::State homeLastMedia;
    void SyncHomeStack(bool animate);
    void DrawHomeStack(ID2D1DeviceContext*,D2D1_RECT_F,float,const std::function<void(D2D1_RECT_F,float,bool,float)>&);
    void InvokeHomeActivity(const std::wstring&,int);
    int referenceVolumePreview=-1;
    std::unique_ptr<Radios> homeRadios;
    ULONGLONG homeLevelTick=0;
    int homeLegibility=-1;
    size_t homeNoticeCount=0;
    std::vector<NotificationFeed::Item> homeNotices;
    std::vector<notice_card::Group> homeNoticeGroups;
    struct HomeNoticeRow {
        enum Kind { Capsule, Group, Entry } kind=Capsule;
        std::size_t item=0,count=1;
        std::wstring action;
        std::vector<UINT32> targets;
        D2D1_RECT_F box{};
        bool full=false;
        notice_card::Capsule card;
        notice_card::Entry entry;
    };
    struct HomeNoticeSpot {
        D2D1_RECT_F box{};
        std::wstring action;
        const std::vector<UINT32>* targets=nullptr;
    };
    struct HomeNoticeSwipe {
        std::vector<UINT32> targets;
        float x=0,y=0,width=0,offset=0,velocity=0,start=0;
        double age=0;
        ULONGLONG last=0;
        bool drag=false,settle=false,remove=false;
    } homeNoticeSwipe;
    std::vector<HomeNoticeRow> homeNoticeRows;
    std::vector<HomeNoticeSpot> homeNoticeSpots;
    D2D1_RECT_F homeNoticeClear{};
    notice_card::Assets homeNoticeArt;
    std::set<std::wstring> homeNoticeOpen;
    std::set<UINT32> homeNoticeFull;
    std::wstring homeNoticePressed;
    float homeNoticeLayoutWidth=-1,homeNoticeContentHeight=24;
    Tween homeNoticeSpace;
    bool homeNoticeMeasured=false;
    void UpdateHomeNotices(const std::vector<NotificationFeed::Item>&);
    void MeasureHomeNotices(float width);
    void DrawHomeNotices(ID2D1DeviceContext*,D2D1_RECT_F,float opacity);
    void ToggleHomeNotice(const std::wstring&);
    void SettleHomeNotice(bool remove);
    void ResetHomeNoticeSwipe();
    int referenceBrightness=-1, referenceBrightnessPreview=-1;
    bool referenceIgnoreEscape=false;
    bool calendarSourceHidden=false;
    size_t referenceStash=0;
    bool referenceShowQuick=false,referencePressed=false,referenceHasMedia=false;
    int referenceCenter=0,referenceY=0;
    float referenceNormalWidth=396,referenceMonitorWidth=0;
    float referenceCompact=282,referenceLimit=438,referenceHeight=554;
    float referenceChipWidth=0;
    compact_media::Space compactSpace;
    LONG lastReserveLeft=0,lastReserveRight=0;
    bool referenceCompactHovered=false;
    RECT referenceWidgetLane{},referenceHomeBounds{},referenceWorldLane{};
    RECT referenceLeftBase{},referenceRightBase{};
    int referenceShift=0,referenceHoveredId=0,referenceDownId=0;
    MediaCard referencePlayer{companion_home::PlayerKeys(),365};
    std::vector<std::pair<int,D2D1_RECT_F>> referenceMediaSpots;
    float referenceScroll=0,referenceOverflow=0,referencePlayerScale=1,referencePlayerLeft=0,referencePlayerTop=0;
    Marquee referenceCompactTitle;
    D2D1_COLOR_F referenceWaveTone{};
    Com<IWICBitmapSource> referenceWaveSource;
    std::vector<std::pair<int,D2D1_RECT_F>> referenceCompactKeys;
    int compactDownKey=0;
    int CompactMediaKey(float x,float y)const;
    compact_notice::Lease inlineNotice;
    Com<IWICBitmapSource> inlineLogoSource;
    Com<ID2D1Bitmap> inlineLogo;
    companion::Row inlineRow;
    std::wstring inlinePressApp,inlinePaintApp;
    UINT32 inlinePaintId=0;
    UINT32 inlinePressId=0;
    bool inlinePressed=false,inlineHover=false,inlineEatRelease=false;
    D2D1_COLOR_F inlineTone{};
    void UpdateInlineFace(const NotificationFeed::Item* current=nullptr);
    bool InlineAllowed(const std::wstring&) const;
    bool probeInlineAllowed=true;
    int inlineSenderCount=0;
    void ClearInlineNotice();
    bool InlineMessage(UINT,WPARAM,LPARAM,LRESULT&);
    static constexpr UINT_PTR inlineExpiryTimer=0xA73;
    companion_motion::Spring referenceHome;
    std::wstring referenceTime,referenceWeather,referenceWorld,referenceZone;
    DWORD foregroundPid = 0;
    std::wstring foregroundName, glanceKey, companionOutput;
    std::vector<companion::Row> glanceRows;
    companion::SourceOrder sourceOrder;
    struct Satellite {std::unique_ptr<Surface> face; std::wstring key,paintToken; RECT rect{}; Tween arrive;};
    std::array<Satellite,4> satellites;
    std::unique_ptr<Surface> sourceGhost;
    HWND sourcePressWindow=nullptr;
    std::wstring sourcePressKey,sourceDropKey;
    POINT sourcePressAt{};
    bool sourceDragging=false;
    D2D1_COLOR_F sourceAlbumTone{};
    Com<IWICBitmapSource> sourceAlbumArt;
    void ArrangeSources();
    bool LayoutSatellites();
    void HideSatellites();
    void ExpandForSatellites(RECT&)const;
    void CancelSourceDrag();
    bool SourcePointer(HWND,const std::wstring&,UINT,LPARAM,LRESULT&,bool main);
    D2D1_COLOR_F SourceTint(const companion::Row&);
    void SourceBadge(ID2D1DeviceContext*,const companion::Row&,float);
    const companion::Row* FindSource(const std::wstring&)const;
    companion_motion::Accent glanceAccent;
    float glanceOldWidth=0,glanceDrawWidth=0,glanceNatural=0;
    std::wstring glanceWidthToken;
    bool glanceHover = false, glancePreview=false, glanceHoverOpening=false;
    ULONGLONG glanceAway=0;
    Com<IWICBitmapSource> glanceArtSource;
    Com<ID2D1Bitmap> glanceArt;
    float glanceAmount = 1;
    ULONGLONG glanceStart = 0, glanceReturnAt = 0;
    std::wstring glanceReturnTo;
    PinnedTrayView pinnedTray;
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<Brightness> homeBrightness;
    std::unique_ptr<WifiWatcher> wifi;
    std::unique_ptr<MediaSession> session;
    std::unique_ptr<MediaDrop> drop;
    std::unique_ptr<LiveActivityDrop> activityDrop;
    std::unique_ptr<LiveActivityDrop> previousActivityDrop;
    std::vector<activity::Item> activities;
    bool clockAligned = false;  // the clock's look waits for a counting activity's next second
    std::set<std::wstring> autoExpandedBuds;
    WifiWatcher::State network;
    MediaSession::State media;
    std::vector<Part> parts, leftParts;
    std::vector<Com<IWICBitmapSource>> noticeIcons;
    struct Art {
        Com<IWICBitmapSource> source;
        Com<ID2D1Bitmap> bitmap;
    };
    Art coverArt;
    std::vector<Art> noticeArt;
    Com<IUnknown> artworkDevice;
    unsigned artworkBuilds = 0;
    bool paletteKnown = false;
    std::vector<std::wstring> noticeApps;
    bool moreNotices = false;
    int volume = 0;
    bool muted = false, concealed = false, reserved = false, probe = false, onBlack = false;
    bool compactInkBusy = false, compactMaterial = false;
    bool compactInkKnown[3]{}, compactDarkInk[3]{};
    bool lightText[2] = {true, true}, inkKnown[2] = {false, false};
    std::wstring language = L"EN", clock, date;
    D2D1_COLOR_F chipTone{};
    int hover = 0, down = 0;
    bool trackingLeft = false, trackingRight = false;
    std::function<int(bool&)> readPower;
    int batteryLevel = -2;
    bool batteryConnected = false;
    int batteryMark = 0;  // the bolt, the shield or the saving mark (otb_battery_mark)
    BatteryCharge charge;
    double charging = -1;

    static void CheckDockReference(std::string& report, auto& expect, auto& bar, auto& pieces, RECT& initial,
        HWND& center, COLORREF& closedColor);
    static void CheckCompactControlSpacing(std::string& report, auto& expect, auto& bar, auto& capture, auto& wide,
        const float& old, auto& originalRows);
    static void CheckThemeAction(auto& expect, auto& bar, HWND& center, auto& face, std::wstring& opened,
        int& bellNotices, auto& centerOf);
    static bool CheckDetailFootprint(auto& bar, auto& referenceWidgets, auto& rightWidgets, const RECT& footprint);
    static void CheckExpandedNoticeItem(auto& expect, auto& bar, auto& notice, LRESULT& ignored);
    static void CapturePausedMedia(auto& expect, auto& bar);
    static void CheckHomePose(std::string& report, auto& expect, auto& bar, RECT& moved, auto& referenceWidgets,
        auto& rightWidgets);
    static void CheckActiveMonitor(auto& expect, RECT& initial, HWND& center);
    static bool CheckNoticeGroups(auto& expect, auto& bar, auto& pieces, HWND& center, auto& notice, auto& newer,
        auto& other);
    static void CheckDetailOrientation(std::string& report, auto& expect, auto& bar, auto& referenceWidgets,
        auto& rightWidgets, RECT& home, auto& detailCollision);
    static void CheckControlDrag(auto& expect, auto& bar, HWND& center);
    static void CheckLiveBackdrop(auto& expect, auto& bar, auto& span, auto& getMatteSpan);
    static void SendHomePointer(auto& expect, auto& bar);
    static bool SampleFrameSpan(std::string& report, auto& bar, HWND& center, auto& span, const wchar_t*& name);
    static void CheckCompanionCalendar(auto& expect, auto& bar);
    static void CheckRetiredControls(auto& expect, auto& migratedStatus, const HWND& statusHost, auto& bar);
    static void CheckWeekdayClock(auto& expect, SYSTEMTIME& first, SYSTEMTIME& second);
    static void CheckIdleDock(auto& expect, auto& migratedStatus, const HWND& statusHost, auto& bar,
        RECT& moved);
    static void CheckHomeClick(std::string& report, auto& expect, auto& bar, RECT& initial, HWND& center,
        RECT& home, const LONG& designedBottom);
    static void CheckFixtureRegion(auto& expect, auto& sample);
    static void CheckUpperPacing(auto& expect);
    static void CheckOpeningSpring(auto& expect);
    static void CheckExpandedColors(std::string& report, auto& expect, auto& bar, HWND& center, RECT& hr,
        auto& quickPlate, const float& scale, const int& dx, const int& dy);
    static void ConnectReferenceWidgets(auto& bar, auto& referenceWidgets, auto& rightWidgets);
    static void CheckSampleNotices(auto& expect, auto& bar, auto& notice);
    static void CheckHomeTargets(auto& bar);
    static void CheckNarrowDisplay(auto& expect, auto& sample);
    static void CheckExpandedMedia(auto& expect, auto& bar);
    static void SetUpHomeSample(auto& expect, auto& sample);
    static void CreateFixtureNotices(auto& notice);
    static void CheckCompactParts(auto& expect, auto& bar, HWND& center);
    static void CheckHomeMount(auto& expect, auto& bar, HWND& center);
    static void CheckPlayerSample(auto& expect, auto& sample);
    static void CheckOpeningPosition(auto& expect, auto& bar, auto& pieces, HWND& center);
    static void CheckMigratedStatus(auto& expect, auto& migratedStatus, auto& bar, RECT& moved);
    static void CheckRoundedRegion(auto& expect, HWND& center, auto& region, RECT& relative);
    static void CheckLiveMaterial(std::string& report, auto& expect, auto& bar, auto& span, auto& getMatteSpan,
        const bool& hasLive);
    static void CheckClockStack(auto& expect, auto& sample, auto& clock, const RECT& before,
        const float& originalSpace);
    static void CheckHomeClose(auto& expect, auto& fixture, auto& bar, HWND& center, RECT& home);
    static void CheckLargePlayer(auto& expect, auto& sample, auto& artSize, const float& small, auto& savePlayer,
        const float& large);
    static void CaptureDarkHome(auto& expect, auto& bar, auto& pieces, HWND& center, COLORREF& openColor,
        auto& samplePlate);
    static void CheckExpandedBounds(auto& expect, auto& bar, auto& pieces, RECT& initial, HWND& center,
        COLORREF& openColor, const POINT& sample, auto& captureHome, RECT& home, RECT& status);
    static void CheckIntermediateNotice(auto& expect, auto& bar, HWND& center, const RECT& first, const float& small,
        RECT& hostMid, RECT& hostAtStart);
    void PlaceTopPill(MONITORINFO& info, float& scale, float& wide);
    void PlaceTopWindows(const MONITORINFO& info, float scale, float wide, float pill, float rightWidth);
    void DrawTopNetwork(ID2D1DeviceContext*& context, float& centerY, auto& part, D2D1_RECT_F& capsule);
    void DrawNoticeCapsule(ID2D1DeviceContext*& context, float& centerY, D2D1_RECT_F& capsule);
    void DrawActivityTitle(ID2D1DeviceContext*& context, float& centerY, auto& part, float& x);
    void DrawTopChevron(ID2D1DeviceContext*& context, float& centerY, float& half, auto& part, float& x);
    void DrawDexCapture(ID2D1DeviceContext*& context, float& centerY, float& half, D2D1_COLOR_F& tint, D2D1_COLOR_F& lit);
    void DrawTopGlyph(ID2D1DeviceContext* context, const Part& part, float inset, float centerY, float half, D2D1_COLOR_F fill,
                      const char* glyph);
    void PressDropTarget();
    void PrepareCompanionPanel(int& id);
    void OpenCalendarCapsule();
    void HandleTopAction(int& id);
    void UpdateCompanionTime();
    bool ResolveTopPiece(WPARAM& wParam, LPARAM& lParam);
    void UpdateInputLanguage();
    bool RefreshPinnedTray();
    bool TrackTopPiece(auto& piece, auto& at, auto& repaint, bool& tracking);
    bool UpdateChargeVisibility(LRESULT& result);
    void UpdateActivitySlots(int& autoExpandIndex, std::wstring& autoExpandKey);
    bool OpenActivityDrop(int& id, size_t& selected);
    void ReconcileNoticeIcons();
    static void CheckArtworkBeforeOpen(auto& record, auto& cachedBuilds, auto& chargeKey, bool& connected, auto& bar,
        auto& notices, auto& builds);
    static void CheckOwnedArtwork(auto& record, auto& cachedBuilds, auto& chargeKey);
    void AdvanceCompactSpace();
    void DrawGlanceShape(auto& row, const float& height, const float& mid, const std::wstring& caption, float& width);
    void DrawSourceMedia(ID2D1DeviceContext*& context, auto& row, const std::wstring& caption, float& width, float& a,
        const float& mid, const float& height, auto& tone, auto& source, auto& face, D2D1_COLOR_F& ink);
    bool DrawGlanceIcon(ID2D1DeviceContext*& context, auto& row, const std::wstring& caption, float& width, float& a,
        const float& mid, const float& height, D2D1_COLOR_F& ink);
    bool DrawGlanceCover(ID2D1DeviceContext*& context, float& width, const float& height, const float& mid, D2D1_COLOR_F& ink);
    bool SelectGlanceSource();
    bool TrackHomeSlider(WPARAM& wParam, LRESULT& result);
    bool DismissGlancePreview();
    std::optional<bool> HandleCompanionGlance(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result);
    RECT ResolveBlockedSpace(const LONG& gap, const RECT& detail, auto& surface, const RECT& base,
        bool& leftSide, const LONG& width, auto& show, const LONG& lo, const LONG& hi);
    void OffsetSideGroup(const RECT& mon, const LONG& gap, const LONG& gutter, RECT& center,
        const RECT& detail, RECT& status);
    void MoveCompanionSlot(const RECT& mon, const LONG& gap, RECT& center, const RECT& detail,
        const LONG& clipboardW, const LONG& rightEdge, RECT& status);
    void StartFinderAnimation();
    void UpdateWingWindow(MONITORINFO& mon, const HMONITOR& display, const int& height, auto& block, auto& borrowed,
        const LONG& room, const int& gap, auto& edge, auto& order);
    static void CheckWingOverlap(auto& check, auto& bar, auto& key, RECT& full);
    static void CheckFixedSource(auto& check, auto& status, auto& bar, const HWND& host, auto& panels,
        auto& keys, RECT& actual, int& trayPress, auto& sourceOf);
    static void CheckStatusRoute(auto& status, auto& bar, auto& quick, auto& notices, auto& clip, RECT& actual);
    static void CheckFlippedWing(auto& check, auto& settings);
    static void CreateFullscreenSource(auto& expect, const HMONITOR& monitor, const RECT& m);
    static void CheckFullscreenExit(auto& expect, auto& settings, auto& bar, float& opacity, bool& parked,
        bool& input, auto& all);
    static void CheckFullscreenInput(auto& bar, auto& left, auto& right, float& opacity, bool& input,
        bool& parked);
    static bool SetFullscreenFixture(auto& settings);
    static void CheckInterruptedTransition(auto& expect, auto& bar, float& opacity, bool& input, bool& parked,
        auto& all);
    static void CheckFullscreenFootprint(auto& expect, auto& bar, auto& left, auto& right, float& opacity,
        bool& input, bool& parked, auto& all, auto& hit);
    void CountHomeRows(const float& left, const float& right, float& y, auto& entry, auto& group);
    bool DrawHomeNoticeRow(ID2D1DeviceContext*& context, D2D1_RECT_F& area, const float& viewBottom,
        const float& viewTop, const D2D1_MATRIX_3X2_F& base, auto& spot, auto& row);
    void SyncSourceOrder(bool& animate);
    void DrawStackItem(ID2D1DeviceContext*& context, auto& card, D2D1_RECT_F& local, auto& spot);
    bool OpenInlineApp(UINT& message, WPARAM& wParam, LPARAM& lParam);
    static void CheckRetainedSource(auto& fixture, auto& check, auto& bar, auto& tap, auto& items, const HWND& old);
    static bool CheckClockSources(auto& original, auto& fixture, bool& passed, auto& checks, auto& check);
    static void CheckDexTimer(auto& check);
    static void CheckExistingAudioRoute(auto& check, auto& bar, int& opened);
    static void CheckOutputCard(auto& check);
    static void CheckRestoredBattery(auto& fixture, auto& record, auto& animationKey, bool& external, int& level,
        auto& bar, auto& power);
    static void SavePowerFrame(bool& passed, auto& frames, auto& bar, auto& bounds, const wchar_t*& name);
    static bool FinishTopPowerReport(bool& passed, auto& checks, auto& frames, double& eventMilliseconds);
    static void CheckExternalPower(auto& record, auto& bar, int& windows, auto& bounds, auto& power, auto& capture);
    static void PreparePowerFixture(auto& fixture);
    static void MeasurePowerAnimation(double& eventMilliseconds, auto& power);
    static void CheckPowerBar(auto& animationKey, auto& bar);
    static void CheckUnplugAnimation(bool& external, auto& power, auto& capture);
    static void CheckRealClock(auto& record, bool& external, auto& bar, auto& power);
    static void CheckConcealedPower(auto& record, bool& external, auto& bar, int& windows, auto& power);
    void AnimateReferenceHome(bool& open, bool& immediate);
    void DrawHomeFrame(const float& scale, ID2D1DeviceContext*& context, auto& state);
    void AnimateNoticeSpace();
    void PopulateHomeState(auto& state);
    void DrawHomeControls(const float& scale, const float& width, auto& face, const float& height, const float& compact,
        const float& centerX, const D2D1_RECT_F& shape, const float& ink, const float& corner, ID2D1DeviceContext*& context);
    void ApplyHomeShape(const float& scale, const float& w, auto& face, const float& h, const float& hostW,
        const float& hostH, const int& x);
    bool CompleteHomeSlider(auto& layout, const float& x, auto& hit, auto& commitVolume, const int& down);
    bool UpdateNoticeSwipe(const float& x, const float& y);
    void CommitHomeVolume(auto& layout, const float& x, auto& liveLevel);
    void InvokeHomeAction(auto& layout, const float& x, auto& hit, std::wstring& liveKey, int& liveAction,
        std::wstring& noticeAction, auto& commitVolume, auto& pressedLive, auto& pressedAction, auto& noticePressed);
    bool ReleaseNoticeSwipe();
    std::optional<bool> BeginHomeInput(UINT& message, WPARAM& wParam, LPARAM& lParam);
    void PressHomeSlider(auto& layout, const float& x, auto& hit, auto& liveLevel);
    void BeginNoticeSwipe(const float& x, const float& y, const float& mx, const float& my, auto& hit,
        auto& noticeSpot);
    void ApplyLiveLevel(auto& commitVolume, auto& id, int& level, bool& force, const ULONGLONG& now);
    void ArrangeReferenceSlots(const RECT& monitor, const float& scale, auto& slots, auto& place);
    static void CheckSatelliteDrop(auto& verify, auto& sample, auto& refresh, auto& faces);
    static void CheckSatelliteFaces(auto& verify, auto& sample, auto& boxes, auto& faces);
    bool MoveDraggedSource(const std::wstring& key, UINT& msg, LRESULT& result, bool& main, POINT& at);
    void HitTestSource(HWND& hwnd, POINT& at);
    bool StopSourceDrag(HWND& hwnd, UINT& msg, bool& main);
    void PlaceSatellite(const size_t& index, auto& sat, auto& row, const bool& fresh, const bool& redrawDpi);
    void CreateSatelliteFace(const size_t& index, auto& sat);
    void PaintSatellite(const HMONITOR& display, const float& scale, const LONG& side, auto& sat,
        const LONG& visibleSide, const RECT& target);
    bool MoveSatellite(bool& changed, MONITORINFO& mi, const HMONITOR& display, const float& scale,
        const LONG& side, const LONG& gap);
    static void CheckHomeStackMotion(auto& expect, auto& fixture, auto& hidden, auto& sample, const RECT& empty,
        const float& emptyHeight, auto& track, auto& clock);
    static void CheckQuickPlate(std::string& report, auto& expect, auto& fixture, auto& bar, HWND& center,
        auto& captureHome);
    static void CheckNoticeSpacing(auto& expect, auto& fixture, auto& bar, HWND& center, auto& face,
        std::wstring& opened, auto& notice, auto& other);
    static void CheckCapsuleDrop(auto& expect, auto& bar);
    static void CheckCompanionTheme(std::string& report, bool& passed, auto& expect, auto& fixture);
    static bool CheckNoticeChanges(auto& expect, auto& fixture, auto& bar, auto& pieces, HWND& center);
    static void CheckCompanionConcealment(std::string& report, auto& expect, auto& fixture, auto& migratedStatus,
        const HWND& statusHost, auto& bar, RECT& moved, auto& referenceWidgets, auto& rightWidgets, auto& pieces,
        RECT& initial, HWND& center, COLORREF& closedColor, COLORREF& openColor, RECT& home);
    static bool CaptureMediaFixture(auto& bar, HWND& center, const wchar_t*& name, auto& savedMedia);
    static void CheckPlayerContraction(auto& expect, auto& fixture, auto& sample, auto& artSize, const float& small,
        const float& large);
    static void CheckNetworkFixture(auto& expect, auto& fixture, auto& sample, auto& artSize, const float& small,
        auto& savePlayer, const float& large);
    static void CheckShiftedWidgets(auto& expect, auto& bar, auto& referenceWidgets, auto& pieces, RECT& initial,
        HWND& center, COLORREF& openColor, const POINT& sample, auto& captureHome, RECT& home, RECT& status,
        RECT& shiftedWidget, RECT& shiftedClock);
    static bool CheckHomeDetails(auto& report, auto& expect, auto& bar, auto& referenceWidgets,
        auto& rightWidgets, auto& pieces, auto& initial, auto& center, auto& openColor, auto& sample, auto& captureHome,
        auto& home, auto& status, auto& fixture);
    static bool CheckCompanionScene(auto& report, auto& expect, auto& fixture, auto& migratedStatus,
        auto& statusHost, auto& bar, auto& moved, auto& referenceWidgets, auto& rightWidgets, auto& pieces);
    static bool CheckCompanionHosts(auto& report, auto& expect, auto& fixture);
    static void CheckExpandedHome(auto& expect, auto& fixture, auto& hidden);
    std::optional<bool> HandleTopPointer(UINT& message, LRESULT& result, auto& piece, auto& at, auto& repaint,
        bool& tracking);
    std::optional<bool> HandleTopTimer(UINT& message, WPARAM& wParam, auto& piece);
    std::optional<bool> HandleTopSystemEvent(UINT& message, bool& isLeft, WPARAM& wParam, LPARAM& lParam, LRESULT& result);
    std::optional<bool> HandleTopDeviceEvent(UINT& message, WPARAM& wParam, LPARAM& lParam);
    std::optional<bool> HandleGlancePointer(UINT& message, WPARAM& wParam, LRESULT& result);
    static void ExerciseFullscreenPresentation(auto& expect, auto& settings, auto& bar, auto& upper);
    static void ExerciseTopPower(auto& fixture, bool& passed, auto& frames, auto& record, auto& animationKey,
        double& eventMilliseconds);
    std::optional<bool> HandleHomePointer(UINT& message, WPARAM& wParam, LRESULT& result, auto& layout, const float& x,
        const float& y, const float& mx, auto& hit, auto& liveLevel);
    bool ReleaseHomePress(auto& layout, auto& x, auto& mx, auto& hit, auto& liveKey, auto& liveAction,
        auto& noticeAction, auto& commitVolume);
    bool PressHomeControl(auto& layout, auto& x, auto& y, auto& mx, auto& my, auto& hit, auto& noticeSpot,
        auto& liveKey, auto& liveAction, auto& noticeAction, auto& liveLevel);
    void ResolveHomeHit(auto& x, auto& y, auto& hit, auto& liveKey, auto& liveAction, auto& noticeAction,
        auto& noticeSpot);
    static void CheckSatelliteMotion(auto& verify, auto& sample, auto& refresh, auto& all, RECT& solo,
        const float& scale, auto& advance);
    static bool CheckPausedMedia(bool& passed, auto& verify, auto& sample, auto& refresh);
    static void CheckSourceArrival(auto& settings, auto& verify, auto& sample, auto& refresh);
};

}  // namespace otb
