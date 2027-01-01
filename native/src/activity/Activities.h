#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include "system/NotificationFeed.h"
#include "gfx/Colours.h"
#include <string>
#include <vector>

namespace otb {
struct LiveActivityArtwork;

// The live activities beside the media: the Windows Clock app's timer and stopwatch (read, never written), and a screen
// recording found on disk (the file a recorder is still writing). Lives on the UI thread.
namespace activity {

// In the order they are kept when not all of them fit.
// the live sources after the Clock app's (custom/LiveSources): a Discord call, Claude answering, a file
// copy or download, the microphone or camera in use, a focus session, the charger just connected, earbuds just connected.
enum class Kind {
    Recording, Timer, Stopwatch, External, Call, Phone, Claude, Transfer, Steam, Privacy, Focus, Charging, Buds, Quiet, Antigravity, ChatGPT, Gemini,
    //17 belonged to the cancelled extraction source. Never reuse a persisted kind ID.
    GalaxyConnect = 18, QuickShare, InternetHelper,
    // another of the owner's Prism devices playing (custom/PrismOverride)
    PrismOverride,
    // Samsung's Bixby for Windows, open or listening (custom/BixbyActivities)
    Bixby,
    // Oriel's pill (activity/OrielActivities): a sign-in code from a notification, the stash of dropped files, and a
    // countdown or focus session started from search.
    LoginCode, Stash, Countdown,
    Strata = 26, LMStudio, OpenCode
};

struct Item {
    Kind kind = Kind::Timer;
    bool running = true;
    double seconds = 0;  // timer: what is left; stopwatch and recording: what has passed
    double total = 0;    // timer: its length
    std::wstring file;   // recording: the video being written
    std::wstring key, label;
    std::shared_ptr<const NotificationFeed::Item> notice;
    UINT accent = colour::kActivity;
    bool lightInk = true;
    std::shared_ptr<LiveActivityArtwork> artwork;
    // the live sources: the line on top (the name or main fact), the thinner one below (time, details),
    // a 0..1 progress (-1 none), and the key that identifies this one (dismissing hides it until the key changes).
    std::wstring title, detail;
    double progress = -1;
    // the program whose icon the chip shows (its path), empty for a symbol.
    std::wstring icon;
    // a symbol of its own instead of its kind's (a Bluetooth device's: a mouse, a keyboard...).
    std::string symbol;
    std::wstring appId, launchTarget;
    HWND sourceWindow = nullptr;
    // Set only for a provider-observed operation in this particular window, not a process-wide signal.
    unsigned long long sourceStarted = 0;
    // A watcher looks when it can, the time goes on meanwhile: `seconds` was right at `measured` (GetTickCount64) and goes
    // up (1) or down (-1) from there, with `wording` giving the detail for it where that holds the time. 0: it stands.
    int counts = 0;
    ULONGLONG measured = 0;
    std::wstring (*wording)(double seconds) = nullptr;
};
// Brings a counting item to this moment.
void Advance(Item& item, ULONGLONG now);
// How long until a view of these has something new to show, in ms: the running one whose second changes first, or the
// usual look for one that does not count. 0 when nothing runs.
constexpr UINT kUsualLook = 500;
UINT NextLook(const Item* items, size_t count);
// true for the kinds custom/LiveSources gives.
inline bool Live(Kind kind) { return kind >= Kind::Call; }
// A press acts at once instead of opening a card: the helper's tab, Prism's record, a sign-in code (copied), the stash.
inline bool DirectPress(Kind kind) {
    return kind == Kind::InternetHelper || kind == Kind::PrismOverride || kind == Kind::LoginCode || kind == Kind::Stash;
}

// Message sent (posted) to every watcher when an item appears, goes, pauses or runs on; the numbers themselves move by
// the clock, so a view that shows them redraws on its own timer.
constexpr UINT kChangedMessage = WM_APP + 171;

void Watch(HWND window);
void Unwatch(HWND window);
// Ordered by Kind.
std::vector<Item> List();
bool Any();
std::wstring Key(const Item& item);
void ObserveNotifications(const NotificationFeed::State& state);
// UI thread: an explicit card activation may unfold its verified window from its visible source.
inline std::function<bool(const Item&)> openSourceWindow;
void OpenItem(const Item& item);
void DismissItem(const Item& item);
std::vector<Item> NotificationItems();
void ResetNotifications();
void NotifyChanged();
bool CheckNotifications();
// UI-thread device events share the same keyed cards in every desktop mode.
bool BudsConnected(const std::wstring& name, const std::wstring& detail);
bool OwnsNotification(const NotificationFeed::Item& notice);
void ArmNotificationExpiry(ULONGLONG deadline);
void ExpireNotifications();

// The Clock app, where its timer and stopwatch are started, paused and reset.
void OpenClock();
// Human-readable enabled Clock alarms from the existing read-only scanner, never inferred from notifications.
std::wstring AlarmSummary();
enum class Control { Toggle, Reset, Lap };
bool ControlItem(const Item& item, Control action);
bool Busy(const Item& item);
bool Failed(const Item& item);
// Takes a timer or stopwatch off the bar until the Clock app starts, pauses or resets it again.
void Dismiss(Kind kind);
// Stops the recording where that can be asked for (Game Bar), else brings the recorder forward.
void StopRecording();

// "4:59", "1:02:03"; a stopwatch with `tenths` gives "00:22.5".
std::wstring Text(const Item& item, bool tenths = false);
std::wstring Title(Kind kind);
// The ui/Glyphs kind and the accent colour of a kind.
const char* Glyph(Kind kind);
UINT Colour(Kind kind);

// what custom/LiveSources found changed; the watchers are told.
void LiveChanged();
// Stops the folder watcher (before exit).
void Shutdown();

// A running 5 minute timer and stopwatch of the probe's own (false: gone again), whatever the Clock app holds.
void Probe(bool show);
// With Probe: live sources of the check's own, shown as the watchers' are.
void ProbeLive(std::vector<Item> items);

// --activity-test: reads a made-up Clock file and watches a recording; true when all of it holds.
bool SelfTest(std::string& report);

}  // namespace activity
}  // namespace otb
