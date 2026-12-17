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

const char* FramePacer::Method() const { return state->method; }

}  // namespace otb
