#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

// Files dragged from Explorer onto one of this app's windows (OLE drag and drop), and files dragged out of it.
namespace otb::file_drop {

// Takes file drops on `window` (the pill, the Now Bar, the live activities): `dropped` gets their paths, `hovering`
// says when files are over it; `over`, when given, says whether they may go to that point (screen pixels). Removed again by Forget (or when the window goes).
void Accept(HWND window, std::function<void(const std::vector<std::wstring>&)> dropped, std::function<void(bool)> hovering = nullptr,
            std::function<bool(POINT)> over = nullptr);
void Forget(HWND window);
// Drags `paths` out (a modal OLE drag, as Explorer's); true when they were dropped somewhere, `moved` when moved.
bool DragOut(const std::vector<std::wstring>& paths, bool& moved);

// Puts the files on the clipboard, as Copy in Explorer does.
bool CopyFiles(const std::vector<std::wstring>& paths);

}  // namespace otb::file_drop
