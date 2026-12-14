#pragma once
#include <windows.h>

#include <string>
#include <vector>

namespace otb::snap_groups {

struct Member {
    HWND handle = nullptr;
    std::wstring title;
    RECT rect{};      // window frame in screen pixels
    RECT workArea{};  // monitor work area in screen pixels
};

struct Group {
    HMONITOR monitor = nullptr;
    RECT workArea{};
    std::vector<Member> members;  // 2..4 tiled windows
};

// Scans current top-level windows to record newly formed Snap Groups and prune dissolved ones.
void Observe();

// Returns all active Snap Groups containing at least one window in `appWindows`.
std::vector<Group> GroupsFor(const std::vector<HWND>& appWindows);

// Restores and raises every window in the Snap Group together, focusing `preferred` last if present.
void Activate(const Group& group, HWND preferred = nullptr);

// Asks every window in the Snap Group to close.
void Close(const Group& group);

// Test helper: pure geometric detection on supplied window rectangles.
std::vector<Group> Detect(const std::vector<Member>& candidates);

}  // namespace otb::snap_groups
