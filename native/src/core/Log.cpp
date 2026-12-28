#include "core/Log.h"

#include <windows.h>
#include <shlobj.h>

#include <cstdio>
#include <mutex>

namespace otb {

namespace {
std::mutex gate;

// The log keeps its last part: past kMost it starts again with the newest kKept of it, once per start.
constexpr LONGLONG kMost = 4 * 1024 * 1024, kKept = 1024 * 1024;

void Trim(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA facts{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &facts)) return;
    if ((LONGLONG(facts.nFileSizeHigh) << 32 | facts.nFileSizeLow) <= kMost) return;
    FILE* file = _wfopen(path.c_str(), L"rb");
    if (!file) return;
    std::string end(size_t(kKept), '\0');
    end.resize(_fseeki64(file, -kKept, SEEK_END) == 0 ? std::fread(end.data(), 1, end.size(), file) : 0);
    std::fclose(file);
    // From the first whole line on.
    const auto line = end.find('\n');
    if (line == std::string::npos) return;
    const std::wstring whole = path + L".tmp";
    file = _wfopen(whole.c_str(), L"wb");
    if (!file) return;
    const size_t size = end.size() - line - 1;
    const bool written = std::fwrite(end.data() + line + 1, 1, size, file) == size;
    if (std::fclose(file) != 0 || !written || !MoveFileExW(whole.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(whole.c_str());
}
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
    DWORD length = GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER", report, 32768);
    if (length > 0 && length < 32768) {
        SHCreateDirectoryExW(nullptr, report, nullptr);
        return report;
    }
    PWSTR local = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) folder = local;
    CoTaskMemFree(local);
    folder += L"\\OneTaskBar\\Native";
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    return folder;
}

void Log(const std::string& area, const std::string& message) {
    std::lock_guard<std::mutex> lock(gate);
    // Never freed: a worker may still write while the program ends, and a freed name made a file of its own.
    static const std::wstring& path = *[] {
        auto made = new std::wstring(DataFolder() + L"\\native.log");
        Trim(*made);
        return made;
    }();
    FILE* file = _wfopen(path.c_str(), L"ab");
    if (!file) return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    std::fprintf(file, "%04d-%02d-%02dT%02d:%02d:%02d.%03d [%s] %s\r\n", now.wYear, now.wMonth, now.wDay, now.wHour,
                 now.wMinute, now.wSecond, now.wMilliseconds, area.c_str(), message.c_str());
    std::fclose(file);
}

}  // namespace otb
