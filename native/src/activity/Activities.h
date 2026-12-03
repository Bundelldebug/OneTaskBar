#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace otb {

// The live activities beside the media: the Windows Clock app's timer and stopwatch (read, never written), and a screen
// recording found on disk (the file a recorder is still writing). Lives on the UI thread.
namespace activity {

// In the order they are kept when not all of them fit.
// the live sources after the Clock app's (activity/LiveSources): a Discord call, Claude answering, a file
// copy or download, the microphone or camera in use, a focus session, the charger just connected, earbuds just connected.
enum class Kind { Recording, Timer, Stopwatch, Call, Phone, Claude, Transfer, Steam, Privacy, Focus, Charging, Buds, Quiet };

struct Item {
    Kind kind = Kind::Timer;
    bool running = true;
    double seconds = 0;  // timer: what is left; stopwatch and recording: what has passed
    double total = 0;    // timer: its length
    std::wstring file;   // recording: the video being written
    // the live sources: the line on top (the name or main fact), the thinner one below (time, details),
    // a 0..1 progress (-1 none), and the key that identifies this one (dismissing hides it until the key changes).
    std::wstring title, detail;
    double progress = -1;
    std::wstring key;
    // the program whose icon the chip shows (its path), empty for a symbol.
    std::wstring icon;
    // a symbol of its own instead of its kind's (a Bluetooth device's: a mouse, a keyboard...).
    std::string symbol;
};
// true for the kinds activity/LiveSources gives.
inline bool Live(Kind kind) { return kind >= Kind::Call; }

// Message sent (posted) to every watcher when an item appears, goes, pauses or runs on; the numbers themselves move by
// the clock, so a view that shows them redraws on its own timer.
constexpr UINT kChangedMessage = WM_APP + 171;

void Watch(HWND window);
void Unwatch(HWND window);
// Ordered by Kind.
std::vector<Item> List();
bool Any();

// The Clock app, where its timer and stopwatch are started, paused and reset.
void OpenClock();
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

// what activity/LiveSources found changed; the watchers are told.
void LiveChanged();
// Stops the folder watcher (before exit).
void Shutdown();

// A running 5 minute timer and stopwatch of the probe's own (false: gone again), whatever the Clock app holds.
void Probe(bool show);

// --activity-test: reads a made-up Clock file and watches a recording; true when all of it holds.
bool SelfTest(std::string& report);

}  // namespace activity
}  // namespace otb
