#pragma once
#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

#include "core/Log.h"

namespace otb::custom {

// a small list of lines kept in the Native folder (UTF-8), for what was seen (badges, notifications).
inline std::vector<std::wstring> LoadLines(const wchar_t* name) {
    std::vector<std::wstring> lines;
    std::wstring file = DataFolder() + L"\\" + name;
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return lines;
    LARGE_INTEGER size{};
    std::string text;
    if (GetFileSizeEx(handle, &size) && size.QuadPart > 0 && size.QuadPart < 262144) {
        text.resize(size_t(size.QuadPart));
        DWORD read = 0;
        if (!ReadFile(handle, text.data(), DWORD(text.size()), &read, nullptr)) read = 0;
        text.resize(read);
    }
    CloseHandle(handle);
    int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    std::wstring wide(size_t(std::max(0, length)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), length);
    size_t at = 0;
    while (at < wide.size()) {
        size_t end = wide.find(L'\n', at);
        if (end == std::wstring::npos) end = wide.size();
        std::wstring line = wide.substr(at, end - at);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (!line.empty()) lines.push_back(line);
        at = end + 1;
    }
    return lines;
}

inline void SaveLines(const wchar_t* name, const std::vector<std::wstring>& lines) {
    std::wstring wide;
    for (const auto& line : lines) wide += line + L"\n";
    int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string text(size_t(std::max(0, length)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), text.data(), length, nullptr, nullptr);
    std::wstring file = DataFolder() + L"\\" + name;
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(handle, text.data(), DWORD(text.size()), &written, nullptr);
    CloseHandle(handle);
}

}  // namespace otb::custom
