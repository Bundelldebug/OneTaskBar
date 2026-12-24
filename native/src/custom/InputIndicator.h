#pragma once
// the 한/A keyboard input indicator in the status capsule and the show-desktop strip.
#include <windows.h>
#include <string>

namespace otb::custom {
// Space for the indicator: 24 DIPs when Windows would show one (several layouts or an IME), otherwise 0.
float InputSlot();
// "한"/"A" for Korean, "あ"/"A", "中"/"英", "A" for English beside Korean, otherwise the language's short name.
std::wstring InputLabel();
// Posts `message` to `target` only when the input label changes (pass nullptr to stop receiving).
void WatchInputLabel(HWND target, UINT message);
void StopInputIndicator();
// Win+Space: Windows' input switcher, what clicking the native indicator does.
void OpenInputSwitcher();
// The Windows taskbar's "show desktop" strip: minimise everything, or restore on the next call.
void ToggleDesktop();
}  // namespace otb::custom
