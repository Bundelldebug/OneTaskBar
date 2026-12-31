#include "gfx/ProbeScreen.h"

#include <dwmapi.h>

#include <vector>

#include "core/Log.h"

namespace otb::probe_screen {
namespace {
constexpr COLORREF kGround = RGB(0x5B, 0x7D, 0xA8);  // under the windows; not black, so that their edges show

HDC Blank(HDC screen, int width, int height) {
    const HDC picture = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    if (bitmap) SelectObject(picture, bitmap);
    return picture;
}

void Free(HDC picture) {
    const HGDIOBJ bitmap = GetCurrentObject(picture, OBJ_BITMAP);
    DeleteDC(picture);
    DeleteObject(bitmap);
}

bool Shown() {
    BOOL shown = TRUE;
    return !GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_IO, &shown, sizeof(shown), nullptr) || shown;
}

void Add(HDC screen, HDC picture, HWND window) {
    int cloaked = 0;
    RECT box{};
    if (!IsWindowVisible(window) || IsIconic(window) || !GetWindowRect(window, &box) || IsRectEmpty(&box)) return;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return;
    const int width = box.right - box.left, height = box.bottom - box.top;
    const HDC one = Blank(screen, width, height);
    if (PrintWindow(window, one, PW_RENDERFULLCONTENT)) BitBlt(picture, box.left, box.top, width, height, one, 0, 0, SRCCOPY);
    Free(one);
}
}  // namespace

HDC Open() {
    const HDC screen = GetDC(nullptr);
    if (Shown()) return screen;
    const RECT all{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                   GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    const HDC picture = Blank(screen, all.right - all.left, all.bottom - all.top);
    SetWindowOrgEx(picture, all.left, all.top, nullptr);
    const HBRUSH ground = CreateSolidBrush(kGround);
    FillRect(picture, &all, ground);
    DeleteObject(ground);
    std::vector<HWND> windows;  // the one in front first
    EnumWindows([](HWND window, LPARAM list) -> BOOL { reinterpret_cast<std::vector<HWND>*>(list)->push_back(window); return TRUE; }, LPARAM(&windows));
    for (auto window = windows.rbegin(); window != windows.rend(); ++window) Add(screen, picture, *window);
    ReleaseDC(nullptr, screen);
    return picture;
}

void Close(HDC picture) {
    if (GetObjectType(picture) == OBJ_MEMDC) Free(picture);
    else if (picture) ReleaseDC(nullptr, picture);
}

HDC Read() {
    if (!Shown()) {
        Log("probe-screen", "FAIL a check that judges the screen runs on a desktop that is not shown");
        ExitProcess(kNotShown);
    }
    return GetDC(nullptr);
}
}  // namespace otb::probe_screen
