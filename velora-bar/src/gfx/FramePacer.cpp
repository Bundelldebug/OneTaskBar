#include "gfx/FramePacer.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include "core/Com.h"
#include "core/Log.h"

namespace otb {

namespace {
using CompositorClockFn = DWORD(WINAPI*)(UINT count, const HANDLE* handles, DWORD timeout);
}

struct FramePacer::State {
    CompositorClockFn compositorClock = nullptr;
    Com<IDXGIOutput> output;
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
    } else {
        // The primary output's vertical blank.
        Com<IDXGIFactory1> factory;
        Com<IDXGIAdapter1> adapter;
        if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.PutVoid())) && SUCCEEDED(factory->EnumAdapters1(0, adapter.Put())) &&
            SUCCEEDED(adapter->EnumOutputs(0, reinterpret_cast<IDXGIOutput**>(state->output.Put())))) {
            state->method = "vblank";
        }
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
    if (state->output && SUCCEEDED(state->output->WaitForVBlank())) return;
    Sleep(state->interval ? state->interval : 1);
}

const char* FramePacer::Method() const { return state->method; }

}  // namespace otb
