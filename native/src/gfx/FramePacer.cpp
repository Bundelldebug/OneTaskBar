#include "gfx/FramePacer.h"

#include <windows.h>

#include <algorithm>

#include "core/Log.h"

namespace otb {

namespace {
// What Windows assumes of a display that does not tell.
constexpr double kUnknownRate = 60;
using CompositorClockFn = DWORD(WINAPI*)(UINT count, const HANDLE* handles, DWORD timeout);
}

struct FramePacer::State {
    CompositorClockFn compositorClock = nullptr;
    double rate = 0;  // 0: to be read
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
    Sleep(DWORD(std::max(1.0, 1000 / Rate())));
}

double FramePacer::Rate() {
    if (state->rate > 0) return state->rate;
    DISPLAY_DEVICEW device{};
    device.cb = sizeof(device);
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); ++i) {
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        // 0 and 1 stand for "the hardware's default" and say nothing.
        if ((device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && EnumDisplaySettingsW(device.DeviceName, ENUM_CURRENT_SETTINGS, &mode) &&
            mode.dmDisplayFrequency > 1)
            state->rate = std::max(state->rate, double(mode.dmDisplayFrequency));
    }
    if (state->rate <= 0) state->rate = kUnknownRate;
    return state->rate;
}

void FramePacer::DisplaysChanged() { state->rate = 0; }

const char* FramePacer::Method() const { return state->method; }

}  // namespace otb
