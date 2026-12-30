#include "gfx/FrameTimer.h"

#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "core/RustFeatures.h"
#include "gfx/FrameClock.h"

namespace otb::frame_timer {
namespace {
// The frame clock knows its steps by an address: one that stays for each window and id.
std::map<std::pair<HWND, UINT_PTR>, std::unique_ptr<char>> keys;
// While Windows runs the messages itself (a file window, a menu, a window being dragged) the frame clock stands. A slow
// look finds that out, and ordinary timer messages move things until the clock is back.
constexpr UINT kLookMs = 100;
UINT_PTR look = 0;
bool standing = false;
double lastFrame = 0;

void CALLBACK Look(HWND, UINT, UINT_PTR, DWORD) {
    const bool stands = otb_display_on() && FrameClock::Milliseconds() - lastFrame > kLookMs;
    if (stands != standing) {
        standing = stands;
        look = SetTimer(nullptr, look, stands ? USER_TIMER_MINIMUM : kLookMs, Look);
    }
    if (!stands) return;
    std::vector<std::pair<HWND, UINT_PTR>> all;
    for (const auto& each : keys) all.push_back(each.first);
    for (const auto& [window, id] : all)
        if (keys.count({window, id}) && IsWindow(window)) SendMessageW(window, WM_TIMER, id, 0);
}

void Watch() {
    if (!keys.empty() == (look != 0)) return;
    if (look) KillTimer(nullptr, look);
    look = 0;
    standing = false;
    if (keys.empty()) return;
    lastFrame = FrameClock::Milliseconds();
    look = SetTimer(nullptr, 0, kLookMs, Look);
}

const void* KeyOf(HWND window, UINT_PTR id) {
    const auto found = keys.find({window, id});
    return found == keys.end() ? nullptr : found->second.get();
}
}  // namespace

void Start(HWND window, UINT_PTR id) {
    if (!window || Running(window, id)) return;
    auto& key = keys[{window, id}];
    if (!key) key = std::make_unique<char>();
    FrameClock::Instance().RunPassive(key.get(), [window, id](double) {
        lastFrame = FrameClock::Milliseconds();
        if (!IsWindow(window)) {
            keys.erase({window, id});
            Watch();
            return false;
        }
        SendMessageW(window, WM_TIMER, id, 0);
        return true;
    });
    Watch();
}

void Stop(HWND window, UINT_PTR id) {
    if (const void* key = KeyOf(window, id)) FrameClock::Instance().Stop(key);
    keys.erase({window, id});
    Watch();
}

bool Running(HWND window, UINT_PTR id) {
    const void* key = KeyOf(window, id);
    return key && FrameClock::Instance().Running(key);
}

}  // namespace otb::frame_timer
