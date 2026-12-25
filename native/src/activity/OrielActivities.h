#pragma once
#include <functional>
#include <string>
#include <vector>

#include "activity/Activities.h"
#include "system/NotificationFeed.h"

// The live activities taken from Oriel's pill (tryoriel.app), kept by this app itself:
// - a sign-in code found in a new notification, with its countdown; a press copies it;
// - the stash: files dropped on the pill, kept (as references) until dragged back out or removed;
// - a countdown or focus session started from search ("타이머 10분", "timer 10 min", "집중 25").
// UI thread only.
namespace otb::activity::oriel {

// Reads new notifications for sign-in codes (called with every notification state).
bool OwnsCode(const std::wstring& appId,UINT32 id);
void ObserveCodes(const NotificationFeed::State& state);
// What is live now, in Kind order (appended to activity::List()).
std::vector<Item> Items();
// The bar can read a timer without loading unrelated activities or stash file paths on paint.
bool CurrentCountdown(Item& item);
// A press on one of these: copies the code, opens the stash, pauses or resumes the countdown. False when the item is
// not one of them.
bool Open(const Item& item);
bool Dismiss(const Item& item);
// The pill takes these at once instead of opening a card for them.
inline bool Direct(Kind kind) { return kind == Kind::LoginCode || kind == Kind::Stash; }

// The stash (its paths, newest last).
std::vector<std::wstring> Stash();
void StashAdd(const std::vector<std::wstring>& paths);
void StashRemove(const std::wstring& path);
void StashClear();
// Shows the stash's own list (launcher/StashPanel), set by main.
inline std::function<void()> openStash;

// Starts a countdown of `seconds` (focus: a focus session), replacing a running one.
void StartCountdown(double seconds, bool focus);
void StopCountdown();
// Shuts down, restarts, sleeps, locks or turns the screen off (RustFeatures.h, power_plan.rs) in `seconds`; beside a
// running countdown. Calling it off also stops a shutdown Windows gives notice of.
void PlanPower(double seconds, int act);
void CancelPower();
// The plan's rest; 0 without one.
double PowerLeft();

// Finds a code in a notification's words ("인증번호 482913", "Your code is 482 913"); empty when there is none.
std::wstring FindCode(const std::wstring& title, const std::wstring& body);
// --island-test: a made-up sign-in code (true) or none (false), and a countdown.
void Probe(bool show);
// --chips-test: the made-up code counts as copied (nothing is put on the clipboard).
void ProbeCopied();
// --oriel-test
bool SelfTest(std::string& report);

}  // namespace otb::activity::oriel
