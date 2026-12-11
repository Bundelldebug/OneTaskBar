#pragma once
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
    float probeHomeViewportLimit=0; // Fixture only: simulate a shorter available work area.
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
    BatteryCharge charge;
    double charging = -1;
};

}  // namespace otb
