#pragma once
#include <map>
#include <string>

namespace otb {

// C# CalendarHolidays.ForYear for the user's region: Korea's public holidays of `year` (관공서의 공휴일에 관한 규정
// 제2·3조, with the lunar ones from ICU's dangi calendar in Windows' icu.dll and the substitute days), keyed by
// yyyymmdd. Other regions get none.
std::map<int, std::wstring> HolidaysFor(int year);

}  // namespace otb
