#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace otb::google_tasks {

struct Reminder {
    std::wstring id;        // local stable id
    std::wstring googleId;  // Google Tasks task id (empty until synced)
    std::wstring title;
    std::wstring dueIso;    // optional YYYY-MM-DD
    bool completed = false;
};

// Loads all active (non-completed) reminders from reminders.json (merging legacy fullscreen-todo.json if present).
std::vector<Reminder> List();

// Adds a new local reminder and pushes it to Google Tasks asynchronously when connected.
bool Add(const std::wstring& title, const std::wstring& dueIso = L"");

// Marks a reminder completed (removes from active list and PATCHes Google Tasks asynchronously when connected).
bool Complete(const std::wstring& id);
bool CompleteAt(int index);

// Opens a clean native dialog to add a new reminder title (and optional YYYY-MM-DD due date).
bool PromptAdd(HWND owner, const std::wstring& dueIso = L"");

// Google Tasks OAuth 2.0 PKCE loopback & REST sync API.
bool Connected();
std::wstring StatusText();
void BeginConnect(std::function<void(std::wstring)> onDone);
void SyncAsync(std::function<void(std::wstring)> onDone = {});
void Disconnect();

}  // namespace otb::google_tasks
