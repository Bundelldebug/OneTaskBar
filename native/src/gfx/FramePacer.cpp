#include "gfx/FramePacer.h"

#include <windows.h>

#include "core/Log.h"

namespace otb {

namespace {
using CompositorClockFn = DWORD(WINAPI*)(UINT count, const HANDLE* handles, DWORD timeout);
}

struct FramePacer::State {
    CompositorClockFn compositorClock = nullptr;
    DWORD interval = 16;
    const char* method = "sleep";
    HANDLE timer = nullptr;
};

FramePacer& FramePacer::Instance() {
    static FramePacer pacer;
    return pacer;
}

FramePacer::FramePacer() : state(new State) {
    HMODULE dcomp = GetModuleHandleW(L"dcomp.dll");
    if (!dcomp) dcomp = LoadLibraryW(L"dcomp.dll");
    if (dcomp) state->compositorClock = reinterpret_cast<CompositorClockFn>(GetProcAddress(dcomp, "DCompositionWaitForCompositorClock"));
    if (state->compositorClock) {
        state->method = "compositor-clock";
    }
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1)
        state->interval = 1000 / mode.dmDisplayFrequency;
    // The ordinary timers are up to 16 ms late, half a picture of the media wave.
    state->timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    Log("pacer", state->method);
}

void FramePacer::Wait() {
    if (state->compositorClock) {
        // Returns once per compositor frame; the timeout keeps a stalled clock from hanging the loop.
        const DWORD result = state->compositorClock(0, nullptr, 100);
        // Occluded displays and NTSTATUS failures can return immediately; only a clock tick/timeout paces us.
        if (result == WAIT_OBJECT_0 || result == WAIT_TIMEOUT) return;
    }
    // WaitForVBlank has no timeout when an output disappears. The UI
    // dispatcher must still process shell input while displays reconnect.
    Sleep(state->interval ? state->interval : 1);
}

bool FramePacer::Rest(double seconds) {
    if (seconds <= 0) return true;
    LARGE_INTEGER due{};
    due.QuadPart = -LONGLONG(seconds * 1e7);
    if (!state->timer || !SetWaitableTimer(state->timer, &due, 0, nullptr, nullptr, FALSE))
        return MsgWaitForMultipleObjectsEx(0, nullptr, DWORD(seconds * 1000) + 1, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_TIMEOUT;
    return MsgWaitForMultipleObjectsEx(1, &state->timer, 1000, QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_OBJECT_0 + 1;
}

const char* FramePacer::Method() const { return state->method; }

}  // namespace otb
