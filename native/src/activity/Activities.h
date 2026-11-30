#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace otb {

// The live activities beside the media: the app's own timer and stopwatch, and a screen recording found on disk
// (the file a recorder is still writing). Windows publishes no state for other apps' timers or recordings, so the
// timer and stopwatch are started here and a recording is recognised by its open video file. Lives on the UI thread.
namespace activity {

// In the order they are kept when not all of them fit.
enum class Kind { Recording, Timer, Stopwatch };

struct Item {
    Kind kind = Kind::Timer;
    bool running = true;
    double seconds = 0;  // timer: what is left; stopwatch and recording: what has passed
    double total = 0;    // timer: its length
    std::wstring file;   // recording: the video being written
};

// Message sent (posted) to every watcher when an item appears, goes, pauses or runs on; the numbers themselves move by
// the clock, so a view that shows them redraws on its own timer.
constexpr UINT kChangedMessage = WM_APP + 171;

void Watch(HWND window);
void Unwatch(HWND window);
// Ordered by Kind.
std::vector<Item> List();
bool Any();

void StartTimer(int seconds);
void AddTime(int seconds);  // to the timer
void StartStopwatch();
void TogglePause(Kind kind);
// Timer: back to its full length, paused. Stopwatch: back to zero, paused.
void Reset(Kind kind);
void Close(Kind kind);
// Stops the recording where that can be asked for (Game Bar), else brings the recorder forward.
void StopRecording();

// Called once when the timer runs out (the item is gone by then).
void OnTimerDone(std::function<void(int total)> done);

// "4:59", "1:02:03"; a stopwatch with `tenths` gives "00:22.5".
std::wstring Text(const Item& item, bool tenths = false);
std::wstring Title(Kind kind);
// The ui/Glyphs kind and the accent colour of a kind.
const char* Glyph(Kind kind);
UINT Colour(Kind kind);

// Stops the folder watcher (before exit).
void Shutdown();

// --activity-test: starts, pauses, reads and times out on the clock; true when all of it holds.
bool SelfTest(std::string& report);

}  // namespace activity
}  // namespace otb
