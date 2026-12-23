#pragma once
#include <windows.h>

#include "system/WindowsUpdate.h"
#include "ui/GlassMenu.h"
#include "ui/Loc.h"
#include "ui/TouchInput.h"

// The menu behind the "restart pending" button, the same on the dock and the top bar.
namespace otb::update_menu {

// Shown at the pointer; 0 when it was closed without a choice.
inline int Ask() {
    POINT at{};
    input::PointerPosition(&at);
    return glass_menu::Run({{1, loc::T(L"업데이트 후 다시 시작"), "windows-update"},
                            {2, loc::T(L"업데이트 후 종료"), "power"},
                            {},
                            {3, loc::T(L"Windows 업데이트 열기"), "settings"}},
                           at);
}

inline void Do(int choice) {
    if (choice == 1) winupdate::RestartWithUpdate();
    else if (choice == 2) winupdate::ShutdownWithUpdate();
    else if (choice == 3) winupdate::OpenSettings();
}

}  // namespace otb::update_menu
