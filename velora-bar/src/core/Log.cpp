#include "core/Log.h"

#include <windows.h>
#include <shlobj.h>

#include <cstdio>
#include <mutex>

namespace otb {

namespace {
std::mutex gate;
}

std::string Narrow(const std::wstring& text) {
    if (text.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring Widen(const std::string& text) {
    if (text.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::wstring DataFolder() {
    wchar_t report[32768];
    DWORD length = GetEnvironmentVariableW(L"VELORABAR_REPORT_FOLDER", report, 32768);
    if (length == 0) length = GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER", report, 32768);
    if (length > 0 && length < 32768) {
        SHCreateDirectoryExW(nullptr, report, nullptr);
        return report;
    }
    PWSTR local = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) folder = local;
    CoTaskMemFree(local);
    folder += L"\\VeloraBar\\Logs";
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    return folder;
}

void Log(const std::string& area, const std::string& message) {
    std::lock_guard<std::mutex> lock(gate);
    static const std::wstring path = DataFolder() + L"\\native.log";
    FILE* file = _wfopen(path.c_str(), L"ab");
    if (!file) return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    std::fprintf(file, "%04d-%02d-%02dT%02d:%02d:%02d.%03d [%s] %s\r\n", now.wYear, now.wMonth, now.wDay, now.wHour,
                 now.wMinute, now.wSecond, now.wMilliseconds, area.c_str(), message.c_str());
    std::fclose(file);
}

}  // namespace otb
