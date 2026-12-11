#include "launcher/NoticePanel.h"
#include "PanelProbe.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"

namespace otb {
namespace {
void WaitForNotice(DWORD duration) {
    ULONGLONG until = GetTickCount64() + duration;
    while (GetTickCount64() < until) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active())
            FrameClock::Instance().Tick();
        Sleep(4);
    }
}
}
bool RunNoticeTest() {
    LauncherPanel::KeepOnDeactivate(true);  // the PC may be in use meanwhile
    NoticePanel notice;
    bool passed = true;
    for (bool expanded : {false, true}) {
        notice.ProbeSample(expanded);
        notice.Open();
        WaitForNotice(2600);
        passed = SaveProbeWindow(notice.Handle(), DataFolder() + (expanded ? L"\\notice-expanded-settled.png" : L"\\notice-stacked-settled.png")) && passed;
        if (expanded) {
            // Use the same fold action as a card press, then let the single capsule settle.
            notice.ProbeGroup(L"id:browser");
            WaitForNotice(550);
            passed = SaveProbeWindow(notice.Handle(), DataFolder() + L"\\notice-folded-settled.png") && passed;
            notice.ProbeGroup(L"id:browser");
            WaitForNotice(550);
            // Scrolled up under the media card's place: the cards there must still be drawn.
            SendMessageW(notice.Handle(), WM_MOUSEWHEEL, MAKEWPARAM(0, short(-WHEEL_DELTA * 3)), 0);
            WaitForNotice(400);
            passed = SaveProbeWindow(notice.Handle(), DataFolder() + L"\\notice-scrolled.png") && passed;
        }
        notice.HideNow();
        WaitForNotice(150);
    }
    // A long list scrolled to the end while media plays: cards in the media card's place must still be drawn.
    notice.ProbeSample(false, 5);
    notice.Open();
    WaitForNotice(2600);
    SendMessageW(notice.Handle(), WM_MOUSEWHEEL, MAKEWPARAM(0, short(-WHEEL_DELTA * 30)), 0);
    WaitForNotice(600);
    passed = SaveProbeWindow(notice.Handle(), DataFolder() + L"\\notice-long-scrolled.png") && passed;
    notice.HideNow();
    return passed;
}
}
