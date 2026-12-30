#pragma once
#include <array>
#include <string>

// The cities the clocks offer: the one list for the settings, the bar's world clock and the desktop's clocks.
namespace otb::cities {

struct City {
    const wchar_t* zone;     // Windows' name of its time zone
    const wchar_t* name;     // as the interface writes it (ui/Loc)
    const wchar_t* compact;  // where there is little room
};

inline constexpr std::array<City, 9> kAll{{
    {L"UTC", L"UTC", L"UTC"},
    {L"Korea Standard Time", L"서울", L"서울"},
    {L"GMT Standard Time", L"런던", L"런던"},
    {L"Romance Standard Time", L"파리", L"파리"},
    {L"Eastern Standard Time", L"뉴욕", L"뉴욕"},
    {L"Pacific Standard Time", L"로스앤젤레스", L"LA"},
    {L"Tokyo Standard Time", L"도쿄", L"도쿄"},
    {L"China Standard Time", L"베이징", L"베이징"},
    {L"AUS Eastern Standard Time", L"시드니", L"시드니"},
}};

inline const City* Find(const std::wstring& zone) {
    for (const auto& city : kAll)
        if (zone == city.zone) return &city;
    return nullptr;
}

// Windows' zone for a name from the time zone database ("Europe/Berlin"), as calendars write it; empty when unknown.
std::wstring FromDatabase(const std::wstring& name);

}  // namespace otb::cities
