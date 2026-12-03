#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include "system/NotificationFeed.h"
#include <string>
#include <vector>

namespace otb {
struct LiveActivityArtwork;

// The live activities beside the media: the Windows Clock app's timer and stopwatch (read, never written), and a screen
// recording found on disk (the file a recorder is still writing). Lives on the UI thread.
namespace activity {

// In the order they are kept when not all of them fit.
enum class Kind { Recording, Timer, Stopwatch, External };

struct Item {
    Kind kind = Kind::Timer;
    bool running = true;
    double seconds = 0;  // timer: what is left; stopwatch and recording: what has passed
    double total = 0;    // timer: its length
    std::wstring file;   // recording: the video being written
    std::wstring key, label;
    std::shared_ptr<const NotificationFeed::Item> notice;
    UINT accent = 0x5269CA;
    bool lightInk = true;
    std::shared_ptr<LiveActivityArtwork> artwork;
};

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
void OpenItem(const Item& item);
void DismissItem(const Item& item);
std::vector<Item> NotificationItems();
void ResetNotifications();
void NotifyChanged();
bool CheckNotifications();

// The Clock app, where its timer and stopwatch are started, paused and reset.
void OpenClock();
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

// Stops the folder watcher (before exit).
void Shutdown();

// A running 5 minute timer and stopwatch of the probe's own (false: gone again), whatever the Clock app holds.
void Probe(bool show);

// --activity-test: reads a made-up Clock file and watches a recording; true when all of it holds.
bool SelfTest(std::string& report);

}  // namespace activity
}  // namespace otb
