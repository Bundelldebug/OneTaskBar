#pragma once
#include <string>

namespace otb {

// Appends a timestamped line to %LOCALAPPDATA%\OneTaskBar\Native\native.log. The C# app's data folder is not touched.
void Log(const std::string& area, const std::string& message);
std::wstring DataFolder();
std::string Narrow(const std::wstring& text);
std::wstring Widen(const std::string& text);

}  // namespace otb
