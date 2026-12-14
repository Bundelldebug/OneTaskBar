#pragma once
#include <vector>

#include "activity/Activities.h"

namespace otb::custom {

// The live activities of the custom build, beside the Clock app's timer and stopwatch and the screen recording:
// a Discord call, Claude (desktop app) answering, a file download (Whale, Chrome, Edge) or Explorer copy, the
// microphone or camera in use, a focus session, the charger and earbuds just connected. A worker thread looks every
// second and tells the activity watchers when what is shown changes (the times move by the watchers' own clocks).
std::vector<activity::Item> LiveItems();
// Hides that kind's current item until it changes (a new call, another file, ...); a focus session ends.
void DismissLive(activity::Kind kind);
// The card's open key: the Discord or Claude window, the Downloads folder (or Explorer's copy window).
void OpenLive(activity::Kind kind);
void OpenLive(const activity::Item& item);
// the keys of the opened cards. Discord: its own mute, deafen and disconnect buttons (pressed through
// UI Automation; Ctrl+Shift+M / D as a fallback). The microphone: the default recording device muted or not. The
// camera: Windows' camera access for desktop apps allowed or denied.
enum class LiveAction { DiscordMute, DiscordDeafen, DiscordLeave, Microphone, Camera };
void RunLive(LiveAction action);
bool MicrophoneMuted();
// Discord's own microphone and headset mute, as its window shows them (read during a call).
bool DiscordMuted();
bool DiscordDeafened();
bool CameraBlocked();
// A focus session of `minutes` (from the status capsule's menu); EndFocus stops it.
void StartFocus(int minutes);
void EndFocus();
bool FocusRunning();
// how far a download or copy of this program has come (its file name in lower case: "whale.exe",
// "chrome.exe", "msedge.exe", "explorer.exe"), 0..1; -2 for an active indeterminate assistant turn; -1 when idle.
double AppProgress(const std::wstring& program);
// the app's Windows taskbar button carries a badge (Discord's unread dot is one).
bool AppAlert(const std::wstring& appId);
// signs that an app finished something while out of sight — its window asked for attention, or it sent
// a notification. Claude's answer ends with one; its window, when hidden, keeps showing the stop key to UI Automation.
void NoteAttention(HWND window);
void NoteNotification(const std::wstring& appId);
// a passing item (the charger, a Bluetooth device just connected) kept until closed, or let go again (then
// it goes after its usual moment). Only those two kinds can be kept.
bool CanKeepLive(activity::Kind kind);
bool LiveKept(activity::Kind kind);
void KeepLive(activity::Kind kind, bool keep);
// Before exit.
void StopLive();

}  // namespace otb::custom
