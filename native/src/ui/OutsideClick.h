#pragma once
#include <windows.h>

#include <algorithm>
#include <functional>
#include <vector>

namespace otb {

// a popup that goes away when the pointer is pressed anywhere outside it (any button). While armed, one
// low-level mouse hook shared by all of them posts `message` to the popup's window; the popup closes itself there,
// on its own thread. `keep` names more places that do not count as outside (the key that opened it).
class OutsideClick {
public:
    ~OutsideClick() { Disarm(); }

    void Arm(HWND target, UINT notice, std::function<bool(POINT)> keepArea = nullptr) {
        window = target;
        message = notice;
        keep = std::move(keepArea);
        if (std::find(Armed().begin(), Armed().end(), this) == Armed().end()) Armed().push_back(this);
        if (!Hook()) Hook() = SetWindowsHookExW(WH_MOUSE_LL, &OutsideClick::Pressed, GetModuleHandleW(nullptr), 0);
    }

    void Disarm() {
        auto& armed = Armed();
        armed.erase(std::remove(armed.begin(), armed.end(), this), armed.end());
        if (armed.empty() && Hook()) {
            UnhookWindowsHookEx(Hook());
            Hook() = nullptr;
        }
    }

    // Checks on own windows are not closed by the presses of whoever uses the PC meanwhile.
    static inline bool ignored = false;

private:
    static std::vector<OutsideClick*>& Armed() {
        static std::vector<OutsideClick*> armed;
        return armed;
    }
    static HHOOK& Hook() {
        static HHOOK hook = nullptr;
        return hook;
    }
    static LRESULT CALLBACK Pressed(int code, WPARAM w, LPARAM l) {
        if (!ignored && code == HC_ACTION && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN)) {
            POINT at = reinterpret_cast<MSLLHOOKSTRUCT*>(l)->pt;
            for (OutsideClick* armed : Armed()) {
                RECT box;
                if (!armed->window || !IsWindowVisible(armed->window) || !GetWindowRect(armed->window, &box)) continue;
                if (PtInRect(&box, at) || (armed->keep && armed->keep(at))) continue;
                PostMessageW(armed->window, armed->message, 0, 0);
            }
        }
        return CallNextHookEx(nullptr, code, w, l);
    }

    HWND window = nullptr;
    UINT message = 0;
    std::function<bool(POINT)> keep;
};

}  // namespace otb
