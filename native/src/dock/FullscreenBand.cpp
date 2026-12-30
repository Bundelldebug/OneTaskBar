#include "dock/FullscreenBand.h"
#include "gfx/Colours.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <cwchar>
#include <string>

#include "core/Com.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr UINT_PTR kWatchTimer = 1;
}  // namespace

bool FullscreenBand::Friendly(HWND window) {
    wchar_t name[128] = L"";
    if (!window || !GetClassNameW(window, name, ARRAYSIZE(name))) return false;
    auto starts = [&name](const wchar_t* prefix) { return _wcsnicmp(name, prefix, wcslen(prefix)) == 0; };
    return starts(L"Chrome_WidgetWin") || wcscmp(name, L"MozillaWindowClass") == 0 || wcscmp(name, L"ApplicationFrameWindow") == 0 ||
           starts(L"PotPlayer") || starts(L"mpv") || starts(L"VLC");
}

void FullscreenBand::AnimateCurtain() {
    curtain->SetContentMotion(0, 1, 0, 0, 0);
    double elapsed = 0;
    auto progress = std::make_shared<double>(elapsed);
    FrameClock::Instance().Run(this, [this, progress](double seconds) {
        *progress += seconds;
        double t = std::min(1.0, *progress / .22);
        curtain->SetContentMotion(float(t >= 1 ? 1.0 : SpringPosition(t, 1)), 1, 0, 0, 0);
        return t < 1 && active;
    });
}

void FullscreenBand::CreateCurtain() {
    curtain.reset(new Surface(L"One TaskBar · 안전 영역", true));
    curtain->OnMessage([this](UINT message, WPARAM w, LPARAM, LRESULT&) {
        if (message != WM_TIMER || w != kWatchTimer) return false;
        Watch();
        return true;
    });
}

void FullscreenBand::Show(HWND over, float height, bool keep) {
    HMONITOR monitor = MonitorFromWindow(over, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return;
    UINT x = 96, y = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y)) || !x) x = 96;
    int tall = int(height * x / 96.f + .999f), width = info.rcMonitor.right - info.rcMonitor.left;
    band = {info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right, info.rcMonitor.top + tall};
    if (!curtain) {
        CreateCurtain();
    }
    curtain->Place(band.left, band.top, width, tall);
    float scale = curtain->Scale();
    curtain->Draw([&](ID2D1DeviceContext* context) {
        Com<ID2D1SolidColorBrush> black;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack), black.Put());
        context->FillRectangle(D2D1::RectF(0, 0, width / scale, tall / scale), black.Get());
    });
    bool fresh = !active;
    active = true;
    pinned = keep;
    revealed = keep;
    leftAt = 0;
    curtain->Show();
    if (fresh && style::Animations()) {
        AnimateCurtain();
    } else {
        curtain->SetContentMotion(1, 1, 0, 0, 0);
    }
    if (reveal) reveal(revealed);
    if (pinned)
        KillTimer(curtain->Handle(), kWatchTimer);
    else
        SetTimer(curtain->Handle(), kWatchTimer, 100, nullptr);
    Log("band", "shown");
}

void FullscreenBand::Hide() {
    if (!active) return;
    active = false;
    revealed = false;
    FrameClock::Instance().Stop(this);
    KillTimer(curtain->Handle(), kWatchTimer);
    curtain->Hide();
    Log("band", "hidden");
}

void FullscreenBand::Watch() {
    POINT at;
    if (!GetCursorPos(&at)) return;
    RECT reach = band;
    reach.bottom += 1;
    if (PtInRect(&reach, at) || (hold && hold())) {
        leftAt = 0;
        if (revealed) return;
        revealed = true;
        if (reveal) reveal(true);
    } else if (revealed) {
        if (!leftAt) {
            leftAt = GetTickCount64();
        } else if (GetTickCount64() - leftAt > 450) {
            revealed = false;
            if (reveal) reveal(false);
        }
    }
}

}  // namespace otb
