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
    NoticePanel notice;
    bool passed = true;
    for (bool expanded : {false, true}) {
        notice.ProbeSample(expanded);
        notice.Open();
        WaitForNotice(2600);
        passed = SaveProbeScreen(DataFolder() + (expanded ? L"\\notice-expanded-settled.png" : L"\\notice-stacked-settled.png")) && passed;
        notice.HideNow();
        WaitForNotice(150);
    }
    return passed;
}
}
