#pragma once
#include <optional>
#include <windows.h>
#include <d2d1_1.h>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "gfx/RunningLight.h"
#include "activity/Activities.h"
#include "custom/Rubber.h"
#include "ui/Marquee.h"

namespace otb {
namespace activity { struct NotificationChecks; }
float LightAt(float track, double milliseconds);

class Surface;

// The live activities beside the dock, after the media capsule (which is one of them). A chip shows its symbol, its
// name and its time or detail (only the symbol when tight); a press opens it in place into a black card with its keys.
// two lines, a glow of the symbol's colour, a progress ring; side by side (drag to reorder; the last
// place takes turns when there is no room for all) or in one bar (NowBarStack: drag or wheel to turn; with media
// playing a new one peeks out from under it and goes back); every movement springs, with a Fluid version (overshoot,
// a light along the edge, growing from a round) beside the plain one.
class ActivityChips {
public:
    // What fits: how many chips beside the media, whether they are only round symbols, and the most the media capsule
    // may take of the room.
    struct Plan {
        int chips = 0;
        bool round = false;
        float mediaRoom = 0;
    };
    // `gap`: the room (DIPs) from the screen's margin to the start piece; `waiting`: activities besides the media.
    static Plan Arrange(float gap, float media, int waiting);  // media: the length the player wants, 0 without it
    // --activity-test
    static bool SelfTest(std::string& report);
    static bool CheckClock();
    bool FlightTarget(HMONITOR on, RECT& rect, const std::wstring& key = {}) const;
    void FlightBump(double progress);

    // Where the media capsule is: shown, its right edge, the line's top, the room before the start piece, and the
    // monitor with its drawing scale. All DIPs of that monitor at that scale.
    struct Place {
        bool shown = true;  // false: something covers the screen
        bool media = false;
        float mediaRight = 0, mediaBottom = 0;  // the capsule's right edge (or bottom, on a side dock)
        float top = 0;                          // the dock line
        float gap = 0;
        float origin = -1;     // without the media, where the chips start (-1: the screen's margin)
        bool centre = false;   // ... centred in `gap` from there
        float middle = -1;     // ... on this x (kept within the room)
        // the row's room (left and right) and the media capsule's folded width — the chips lay out the
        // whole row, the media capsule's place included.
        float roomLeft = -1, roomRight = -1, mediaWidth = 0;
    };
    ActivityChips(std::function<Place()> place, std::function<HMONITOR()> monitor);
    ~ActivityChips();
    // Reads the activities and where the media capsule is again.
    void Refresh();
    void Fold();
    bool Expanded() const { return open >= 0; }
    // Actual chip width, including the leading media gap only when media is present.
    float Reserved(float gap, float media) const;
    // The chips' length down a side dock.
    float SideLength(bool media) const;
    std::function<void()> expanding;
    // An activity came, went or changed state; without it the chips just refresh.
    std::function<void()> changed;
    // --activity-shot: opens the chip at `index`.
    void ProbeOpen(int index) { Open(index); }
    // --chips-test: the place of the first item of `kind` (-1 none), and the copy key of an open code card.
    int ProbeFind(activity::Kind kind) const {
        for (size_t i = 0; i < items.size() && i < chips.size(); ++i)
            if (items[i].kind == kind) return int(i);
        return -1;
    }
    void ProbeCopy() { CopyCode(); }
    void ProbeOpenWith(std::function<void(const activity::Item&)> run) { probeOpen = std::move(run); }
    HWND Handle() const;

    // NowBarStack: the items take turns in one bar (Galaxy) instead of standing side by side.
    std::function<bool()> mediaPresent;
    // Puts the media capsule's window over these (a peeking item comes out from under it).
    std::function<void()> raiseMedia;
    bool Stacked() const { return stack; }
    // The media gives its place to the item chosen in one bar.
    bool MediaYields();
    // The next (1) or previous (-1) item in one bar.
    void Switch(int direction, bool horizontal = false);
    // How many take turns, and which shows (media first).
    std::pair<int, int> Dots();
    // the one-bar dots show for a moment after a turn: 1 then, fading to 0.
    float DotsAlpha() const;
    // the media capsule moved; the chips after it follow at once.
    void Follow();
    // where the media capsule's place in the row starts (-1: not laid out here); dragging it to another
    // place (the offset from where the drag began, DIPs) and letting go; the place moved; the player is open.
    float MediaSlot() const { return mediaSlotX; }
    // the media capsule folded to a round (NowBarRound "always", and it is not the leftmost).
    bool MediaRound() const { return mediaRound; }
    void MediaDrag(float offset);
    void MediaDragEnd();
    bool CanDragMedia() const { return !stack && !style::DockVertical() && !chips.empty(); }
    std::function<void()> mediaMoved;
    std::function<bool()> mediaOpen;

private:
    friend class DockDisplays;
    friend bool activity::CheckNotifications();
    friend struct activity::NotificationChecks;
    enum Hot : int { kOpen = 1, kClose, kStop, kCard, kMore, kToggle, kReset, kLap, kMute, kDeafen, kLeave, kMic, kCam, kKeep, kCopy, kChip = 100 };
    struct Box {
        float x = 0, y = 0, w = 0, h = 0;
    };
    void CancelHold();
    void CopyCode();
    // A chip's movement: where it is drawn, its speed, how far it has come in (0 new .. 1 there).
    struct Motion {
        float x = 0, speed = 0;
        float w = 0, wSpeed = 0;   // its width moves too (round <-> full), with a little bounce
        float target = 0;          // the place it was last sent to
        double wait = 0;           // it starts moving at this (paced) time — a gap held, a stagger
        float appear = 0, appearSpeed = 0;
        double appearTime = 0;
        bool placed = false;
    };
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Open(int index);
    std::wstring pendingOpen;
    void OpenAny(int index);
    void OpenKey(const std::wstring& key);
    void ShowList();
    void Layout();
    void LayoutChips();
    Box CardBox() const { return CardBox(open); }
    Box CardBox(int index) const;
    Box Drawn(size_t index) const;
    void Paint();
    void PaintLoadingBars();
    // What moves for minutes on chips at rest, the light along an answering assistant's chip and a turning record, is a
    // picture over them that is only moved (Lifted). While chips come, go, open or are dragged they draw it themselves.
    struct Lift {
        RunningLight light;
        MovingPicture picture;  // the record
        bool disc = false;
    };
    std::map<std::wstring, std::unique_ptr<Lift>> lifts;
    bool lifted = false;
    std::wstring tickWords;  // what the row said when the clock last drew it
    void ArmClock();
    std::wstring RowWords() const;
    bool Still() const;
    void MakeLifts();
    bool MoveLifts();
    // one drawing at the end of the frame for all its springs (placing the window first if any asked).
    void FrameDraw(bool place);
    bool framePlace = false;
    void PlaceWindow();
    void Tick();
    void Animate();
    void AnimateCard();
    void StepMotions(double seconds, bool& moving);
    std::vector<activity::Item> Ordered();
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    std::function<Place()> place;
    std::function<HMONITOR()> monitor;
    std::unique_ptr<Surface> surface;
    std::vector<activity::Item> items;  // what each chip shows
    std::vector<Box> chips;             // where each shown item's chip belongs
    Box card, host;
    bool round = false;
    int open = -1;           // the item whose card is open (or folding)
    unsigned long long copyAt = 0;  // a sign-in code was copied from its card (its digit boxes turn green one by one)
    bool folding = false;
    activity::Kind openKind = activity::Kind::Timer;
    std::wstring openKey, preferredKey;
    std::function<void(const activity::Item&)> probeOpen;
    bool fixedProbe = false;
    std::function<void(const activity::Item&, activity::Control)> probeControl;
    POINT heldAt{};
    int heldIndex = -1;
    bool longPressed = false;
    float flightLight = 0;
    double grow = 0;         // 0 chip .. 1 card
    double growTime = 0, growFrom = 0, growTo = 0, growSpeed = 0;
    // as the media player — across (x, width) and down (y, height) on their own springs.
    double growAcross = 0, growDown = 0, fromAcross = 0, fromDown = 0;
    bool shown = false;
    int pressed = 0;
    struct Spot {
        D2D1_RECT_F rect;
        int id;
    };
    std::vector<Spot> spots;
    HHOOK outside = nullptr;

    bool stack = false, outlined = true;
    int selected = 0;                      // in one bar: 0 the media (when there is media), then the items in order
    std::set<std::wstring> seen;           // the items that were there, to turn to (or peek with) a new one
    std::set<std::wstring> autoExpandedBuds;
    bool seenOnce = false;
    int overflowAt = -1, overflowCount = 0, overflowIndex = 0;  // the last place's turns when not all fit
    std::map<std::wstring, Motion> motions;
    bool animating = false;
    // A held chip: dragged to reorder (side by side), pulled with resistance (otherwise).
    int held = -1;
    float heldFrom = 0, heldPull = 0, heldScale = 1;
    // where in the held chip it was pressed (DIPs from its left), its width then, and where the pointer is
    // along the row now — a chip changing shape while dragged shrinks or grows about the pressed point.
    float heldGrab = 0, heldWidth = 0, heldPointer = 0;
    POINT heldStart{};
    bool heldDragged = false, reordering = false;
    // One bar with media: a new item peeks out from under the media capsule, then goes back.
    std::wstring peek;
    bool peekOut = false;
    // in one bar the items change up/down or left/right — the last turn's direction, axis, and held pull.
    int turned = 1;
    bool turnedHorizontal = false;
    ULONGLONG turnedAt = 0;
    float pullX = 0, pullXSpeed = 0;
    float pullY = 0, pullYSpeed = 0;
    bool pullHorizontal = false;
    int pullIndex = -1;  // the chip pulled to switch
    custom::Rubber rubber;  // pulling the whole window (one chip alone)
    // a chip that went keeps being drawn while it leaves (fades and sinks; Fluid: draws in to a round).
    struct Leaving {
        activity::Item item;
        Box box;
        double start = 0;
        std::wstring id;
    };
    std::vector<Leaving> leaving;
    // Fluid (after the media player's): when the card began opening (its keys come out of rounds a small
    // orb leaves as it passes) and folding (the orb carries the card back to its chip's symbol and settles there).
    double cardAt = -1, foldAt = -1, revealUntil = 0;
    std::wstring foldId;
    Box foldFrom;
    int revealFrames = 0;
    // the opened card's name and detail run like the media player's title when longer than their room.
    Marquee cardTitle, cardDetail;
    bool cardScrolling = false;
    bool discTimer = false;
    void SetDiscTimer(bool active);
    bool NeedsFrames() const;
    static constexpr float kLoadingLeast = 80;  // a chip has to be wider to show the bar of an answering assistant
    activity::Kind lastCardKind = activity::Kind::Timer;
    int cardKeys = 0;           // the open card's keys at its last drawing,
    float cardLastKey = 0;      // and its rightmost key's middle from the card's left (where the folding orb starts)
    void RunReveal(double length);
    // the order of the row by kind ("M" the media capsule), kept on disk; the ones placed by hand.
    std::vector<std::wstring> order;
    // the order when a chip was pressed: a drag that is cancelled (focus taken, capture lost) puts it back.
    std::vector<std::wstring> orderAtPress;
    std::set<std::wstring> arranged;
    bool orderLoaded = false;
    void LoadOrder();
    void SaveOrder();
    std::vector<std::wstring> rowTokens;  // the row as laid out, left to right
    float mediaSlotX = -1, mediaDragFrom = -1;
    float mediaDragWidth = 0;   // the media capsule's width when its drag began
    bool mediaDragOpen = true;  // it was open (not round) then — it keeps that shape until let go
    bool mediaDragging = false;
    bool alwaysRound = false, headlineStyle = false, cardRim = false;
    // Where the answering light's track begins: beside the headline tile, not under it.
    float LoadingLead() const { return headlineStyle ? 48.f : 16.f; }
    bool openChosen = false;  // NowBarOpen is in the settings
    int openPrefer = 0;  // NowBarOpen: the one kept open among rounds — 0 the leftmost, 1 the screen's middle, 2 the rightmost
    bool mediaRound = false;
    bool mediaWas = false;  // the media capsule was in the row at the last layout
    double holdUntil = 0;   // the row keeps its places until then (a gap held)
    std::vector<bool> roundAt;  // each chip's own shape (only the leftmost item stays open when always round)

    void StepCardSpring(auto& settle);
    void RemoveDepartedChips(double& seconds, bool& moving, bool& fluid, double& pace);
    void StepChipAppearance(double& seconds, bool& moving, bool& fluid, double& pace, auto& motion);
    void AdvanceChipMotion(double& seconds, bool& moving, bool& fluid, double& pace, size_t& index, auto& motion);
    void ApplyRowOrder(float& dx, auto& motion);
    bool TrackHeldDrag(POINT& placement, float& dx);
    void SelectChip(int& id);
    bool FinishHeldPull();
    void UpdateHeldPosition(LPARAM& lParam, float& scale, float& x);
    void OpenChipSource();
    void DispatchLiveAction(int& id);
    void ActivateOpenItem(int& id);
    void ReleasePressedChip(int& id, int& was);
    void MarkNewItems(std::wstring& autoExpandBudsKey);
    void RetireRow();
    void ReadChipOrder();
    void ReconcileRunningItems(std::wstring& autoExpandBudsKey);
    void RestoreOpenActivity();
    void UpdateWideMotion(auto& placement, bool& side, bool& peeking);
    void ArrangeExpandedRow(auto& placement, bool& mediaIn, float& mediaWidth, int& mode, auto& seq, auto& widthAt, auto& startOf,
        int& opened);
    void CenterChipRow(auto& seq, auto& widthAt, auto& startOf, int& opened);
    void ArrangeVisibleChips();
    bool BuildChipPlan(auto& placement, auto& all, bool& side);
    void MapChipIndices(auto& placement, auto& all, bool& media, bool& side, bool& peeking);
    void PlaceMediaSlot(auto& placement, bool& laidOut);
    void UpdateVisibleChips(auto& all, int& total, int& chipCount);
    void CollectRowMedia(auto& centreMedia, bool& side);
    float ResolveMediaItem(float& mediaWidth, int& mode, auto& seq, size_t& t, int& opened, bool& media);
    void MakeRowToken(bool& mediaIn, auto& wanted, auto& seq);
    bool UpdateChipVisibility(auto& placement, auto& all, auto& centreMedia);
    void MeasureChipHost();
    void DrawChipArrival(auto& local, const double& now, auto& join, auto& drawChip, size_t& index);
    void DrawFoldingOrb(auto& local, bool fluid, double now, ID2D1DeviceContext* context);
    void DrawRestingChips(auto& local, double now, auto& join, auto& drawChip);
    void DrawChipClose(auto& local, const bool& fluid, const double& now, ID2D1DeviceContext*& context, auto& drawChip,
        auto& gone, float& progress);
    void DrawCopyKey(const D2D1_COLOR_F& light, ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box,
        const bool& copied);
    float ComputeKeyGrowth(const double& atNow, const bool& reveal, const float& kOrb, const int& lastIndex,
        auto& reachedAt, int& index, float& bloom);
    void PaintCardActions(const D2D1_COLOR_F& light, ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box,
        float& alpha);
    void DrawRecordingCard(const D2D1_COLOR_F& light, ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha);
    void PaintChipContents(ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box, float& fullRight, int& slot,
        auto& face, const bool& pill, D2D1_RECT_F& disc, float& words);
    void DrawKeyBloom(ID2D1DeviceContext*& context, const double& atNow, D2D1_POINT_2F& centre, float& growth, float& bloom,
        auto& body);
    void DrawCardBackground(const D2D1_COLOR_F& ground, ID2D1DeviceContext*& context, auto& item, float& expansion, D2D1_RECT_F& box);
    void DrawChipSymbol(const D2D1_COLOR_F& light, ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box,
        float& radius, const bool& pill, const bool& copied, const bool& clock, const D2D1_COLOR_F& accent,
        D2D1_RECT_F& disc, D2D1_POINT_2F& centre);
    void DrawChipFace(const D2D1_COLOR_F& ground, const D2D1_COLOR_F& light, const bool& fluid,
        ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box, float& fullRight, float& alpha, double& since,
        int& slot);
    void UpdateCardScrolling(bool& scrolling);
    void DrawDepartingChips(auto& local, const bool& fluid, const double& now, ID2D1DeviceContext*& context, auto& drawChip);
    void DrawChipTransition(auto& local, auto& drawChip, auto& item, auto& from, float& expansion);
    bool PrepareKeyOrbit(D2D1_RECT_F& box, const bool& reveal, int& keyIndex, float& lastKey);
    void PaintKeyOrbit(ID2D1DeviceContext*& context, const double& atNow, const float& kOrbSpeed, const float& kOrb,
        const double& kToFirst, const D2D1_POINT_2F& icon, const D2D1_POINT_2F& firstKey, float& middle, float& lastKey,
        double& t, double& end);
    void DrawKeyDisc(ID2D1DeviceContext*& context, float& keyAlpha, float& x, float& middle, int& keyIndex,
        auto& grown, auto& bloomed, int& id, const wchar_t*& sign, D2D1_COLOR_F& face, D2D1_COLOR_F& ink);
    static void CheckChipRefresh(auto& check, auto& pump, auto& view, int& commands, int& opened, auto& last,
        auto& press);
    static LPARAM CheckClockBox(auto& view, int& id, bool& up);
    static void CheckClockRelease(auto& check, auto& pump);
    static void CheckSeconds(auto& check);
    static void CheckLight(auto& check, auto& pump);
    static void CheckHoldRelease(auto& check, auto& pump, ActivityChips& view, auto& press, const int& opened);
    std::optional<bool> HandleChipPress(UINT& message, LPARAM& lParam, LRESULT& result, float& scale, float& x, auto& hit);
    std::optional<bool> HandleChipMove(UINT& message, WPARAM& wParam, LPARAM& lParam, float& scale);
    std::optional<bool> HandleChipRelease(UINT& message, LPARAM& lParam, auto& hit);
    std::optional<bool> HandleChipTimer(UINT& message, WPARAM& wParam);
    int HitChip(float& x, float& y);
    void ArrangeChipSequence(auto& placement, auto& all, bool& mediaIn);
    bool PaintSpecialCard(ID2D1DeviceContext* context, const activity::Item& item, D2D1_RECT_F box, float alpha);
    void PaintRevealedActions(const D2D1_COLOR_F& light, ID2D1DeviceContext* context, const activity::Item& item,
        float expansion, D2D1_RECT_F box, float alpha, double atNow, bool reveal, const D2D1_POINT_2F& icon,
        int lastIndex, const D2D1_POINT_2F& firstKey);
    void PaintExpandedChip(auto& local, auto& ground, auto& light, auto& fluid, auto& join, auto& context, auto& drawChip);
};

}  // namespace otb
