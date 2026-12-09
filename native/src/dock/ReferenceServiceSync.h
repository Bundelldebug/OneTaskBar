#pragma once
#include "core/Json.h"
#include <windows.h>
#include <string>
namespace otb::reference_service::sync {
// Poll is non-blocking; no work is scheduled for unknown, unconfigured or test-mode sources.
Json Poll(const std::string& source);
bool Configure(const std::string& source, HWND parent);
bool Enabled(const std::string& source);
bool Check(std::string& report);
}
