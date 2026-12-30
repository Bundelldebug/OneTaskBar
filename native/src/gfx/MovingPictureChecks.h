#pragma once
#include <windows.h>

#include <functional>
#include <vector>

namespace otb {
// The screen's own pixels there, top down, BGRX.
std::vector<UINT32> ReadScreen(const RECT& area);
void CheckHandover(const std::function<void(const wchar_t*, bool)>& check, const std::function<void(DWORD)>& pump);
void CheckMovingPicture(const std::function<void(const wchar_t*, bool)>& check, const std::function<void(DWORD)>& pump);
}  // namespace otb
