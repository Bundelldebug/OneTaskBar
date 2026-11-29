#pragma once
#include <windows.h>

#include <functional>

namespace otb {

// The Windows key (C# VolumeKeys / StartKeyGesture): pressed and released alone it opens the native Start, and Win+S the
// native search. Every key still reaches Windows except that final Win release (and the S), which is sent again after
// an unused key (0xE8) so the Windows Start menu does not open; nothing is ever held back, so no key can stick.
class StartKey {
public:
    // Both are posted to `window` as `message` (wParam 0: Start, 1: search); the hook itself does no work.
    StartKey(HWND window, UINT message);
    ~StartKey();
    StartKey(const StartKey&) = delete;
    StartKey& operator=(const StartKey&) = delete;

private:
    static LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l);
};

}  // namespace otb
