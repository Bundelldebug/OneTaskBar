#include "system/Cities.h"

#include <windows.h>

namespace otb::cities {

std::wstring FromDatabase(const std::wstring& name) {
    // Windows' own ICU knows them all (Windows 10 1903 and later).
    using Convert = int (*)(const wchar_t* id, int length, wchar_t* zone, int capacity, int* status);
    static const Convert convert = [] {
        HMODULE icu = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return icu ? reinterpret_cast<Convert>(reinterpret_cast<void*>(GetProcAddress(icu, "ucal_getWindowsTimeZoneID"))) : nullptr;
    }();
    if (!convert || name.empty()) return {};
    wchar_t zone[128] = L"";
    int status = 0;
    const int length = convert(name.c_str(), int(name.size()), zone, ARRAYSIZE(zone), &status);
    return status <= 0 && length > 0 && length < int(ARRAYSIZE(zone)) ? std::wstring(zone, size_t(length)) : std::wstring();
}

}  // namespace otb::cities
