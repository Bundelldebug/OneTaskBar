#pragma once
#include <windows.h>

#include <string>

// Who the administrator helper listens to. Its window takes messages from every program of the user, so before doing
// anything it asks the app itself: the control window has to belong to the program file written down in Program Files
// when Windows asked for consent, and that window has to say that it is asking for exactly this.
namespace otb::admin::trust {

// The question to the app's control window: wParam the request, lParam its window. Answered with 1.
constexpr UINT kConfirm = WM_APP + 97;

// ---- in the app ----
// Sends one request to the helper and answers its question meanwhile. True when the helper did it.
bool Request(HWND helper, UINT message, HWND target);
// The answer to kConfirm.
LRESULT Answer(UINT message, HWND target);

// ---- in the helper ----
// The app's control window, null when there is none or it belongs to another program than `program`.
HWND App(const std::wstring& program);
bool Confirmed(const std::wstring& program, UINT message, HWND target);
// The program file kept beside the helper in `folder`; writing needs administrator rights there.
std::wstring Program(const std::wstring& folder);
bool Keep(const std::wstring& folder, const std::wstring& program);
void Forget(const std::wstring& folder);

// Own windows only; the elevated way itself needs the user's consent.
bool SelfTest();

}  // namespace otb::admin::trust
