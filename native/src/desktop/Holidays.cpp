#include "desktop/Holidays.h"

#include <windows.h>

#include <algorithm>
#include <set>
#include <vector>

namespace otb {

namespace {

// Days since 1970-01-01 for a civil date, and back (Howard Hinnant's algorithms).
long long DaysFrom(int y, int m, int d) {
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    long long yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
void Civil(long long z, int& y, int& m, int& d) {
    z += 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    d = int(doy - (153 * mp + 2) / 5 + 1);
    m = int(mp < 10 ? mp + 3 : mp - 9);
    y = int(yoe + era * 400 + (m <= 2));
}
int Weekday(long long day) { return int(((day % 7) + 7 + 4) % 7); }  // 0 Sunday; 1970-01-01 was a Thursday
int Key(long long day) {
    int y, m, d;
    Civil(day, y, m, d);
    return y * 10000 + m * 100 + d;
}

// ICU's C API from Windows' icu.dll (Windows 10 1903+).
using UCalendar = void;
using OpenFn = UCalendar*(__cdecl*)(const wchar_t*, int, const char*, int, int*);
using CloseFn = void(__cdecl*)(UCalendar*);
using SetMillisFn = void(__cdecl*)(UCalendar*, double, int*);
using GetFn = int(__cdecl*)(const UCalendar*, int, int*);
constexpr int kMonth = 2, kDate = 5, kLeap = 22;  // UCAL_MONTH, UCAL_DATE, UCAL_IS_LEAP_MONTH

// The civil day in [from, from + span) whose dangi date is month/day (not a leap month), or -1.
long long Lunar(int year, int month, int dayOfMonth, int fromMonth, int span) {
    static HMODULE icu = LoadLibraryW(L"icu.dll");
    if (!icu) return -1;
    auto open = reinterpret_cast<OpenFn>(GetProcAddress(icu, "ucal_open"));
    auto close = reinterpret_cast<CloseFn>(GetProcAddress(icu, "ucal_close"));
    auto setMillis = reinterpret_cast<SetMillisFn>(GetProcAddress(icu, "ucal_setMillis"));
    auto get = reinterpret_cast<GetFn>(GetProcAddress(icu, "ucal_get"));
    if (!open || !close || !setMillis || !get) return -1;
    int status = 0;
    UCalendar* calendar = open(L"UTC", -1, "ko_KR@calendar=dangi", 0, &status);
    if (!calendar || status > 0) return -1;
    long long found = -1, first = DaysFrom(year, fromMonth, 1);
    for (long long day = first; day < first + span && found < 0; ++day) {
        status = 0;
        setMillis(calendar, double(day) * 86400000.0 + 43200000.0, &status);
        if (get(calendar, kMonth, &status) == month - 1 && get(calendar, kDate, &status) == dayOfMonth && get(calendar, kLeap, &status) == 0 && status <= 0) found = day;
    }
    close(calendar);
    return found;
}

enum class Substitute { None, Sunday, Weekend };
struct Holiday {
    long long first, last;
    std::wstring name;
    Substitute rule;
};

bool Korea() {
    wchar_t locale[LOCALE_NAME_MAX_LENGTH] = L"";
    GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);
    wchar_t region[16] = L"";
    GetLocaleInfoEx(locale, LOCALE_SISO3166CTRYNAME, region, 16);
    return _wcsicmp(region, L"KR") == 0;
}

}  // namespace

static std::map<int, std::wstring> AddCalendarHolidays(auto& dates, auto& holidays, auto& byDay, auto& overlaps) {
    // Substitute days, the holidays taken by their last day.
    std::vector<Holiday> ordered = holidays;
    std::stable_sort(ordered.begin(), ordered.end(), [](const Holiday& a, const Holiday& b) { return a.last < b.last; });
    std::set<long long> replacedOverlaps;
    for (const auto& holiday : ordered) {
        if (holiday.rule == Substitute::None) continue;
        bool needed = false;
        long long overlap = -1;
        for (long long day = holiday.first; day <= holiday.last; ++day) {
            int weekday = Weekday(day);
            if (weekday == 0 || (weekday == 6 && holiday.rule == Substitute::Weekend)) {
                needed = true;
                break;
            }
            if (overlaps.count(day) && weekday != 6) {
                needed = true;
                overlap = day;
                break;
            }
        }
        if (!needed) continue;
        if (overlap >= 0 && !replacedOverlaps.insert(overlap).second) continue;
        long long next = holiday.last + 1;
        while (byDay.count(next) || Weekday(next) == 6 || Weekday(next) == 0) ++next;
        byDay[next] = L"대체공휴일 · " + holiday.name;
    }
    for (const auto& [day, name] : byDay) dates[Key(day)] = name;
    return dates;
}

static void AddSubstituteDays(int& year, auto& holidays) {
    auto add = [&](int m, int d, const wchar_t* name, Substitute rule, bool threeDays = false) {
        long long day = DaysFrom(year, m, d);
        holidays.push_back(Holiday{threeDays ? day - 1 : day, threeDays ? day + 1 : day, name, rule});
    };
    add(1, 1, L"신정", Substitute::None);
    add(3, 1, L"삼일절", year >= 2021 ? Substitute::Weekend : Substitute::None);
    add(5, 5, L"어린이날", year >= 2014 ? Substitute::Weekend : Substitute::None);
    add(6, 6, L"현충일", Substitute::None);
    add(8, 15, L"광복절", year >= 2021 ? Substitute::Weekend : Substitute::None);
    add(10, 3, L"개천절", year >= 2021 ? Substitute::Weekend : Substitute::None);
    add(12, 25, L"성탄절", year >= 2023 ? Substitute::Weekend : Substitute::None);
    if (year >= 2013) add(10, 9, L"한글날", year >= 2021 ? Substitute::Weekend : Substitute::None);
    if (year >= 2026) {
        add(5, 1, L"노동절", Substitute::Weekend);
        add(7, 17, L"제헌절", Substitute::Weekend);
    }
    if (year == 2026) add(6, 3, L"전국동시지방선거", Substitute::None);
}

std::map<int, std::wstring> HolidaysFor(int year) {
    std::map<int, std::wstring> dates;
    if (!Korea()) return dates;
    std::vector<Holiday> holidays;
    AddSubstituteDays(year, holidays);
    // 설날, 부처님오신날, 추석 from the lunar calendar.
    Substitute festival = year >= 2014 ? Substitute::Sunday : Substitute::None;
    long long seol = Lunar(year, 1, 1, 1, 60), buddha = Lunar(year, 4, 8, 4, 75), chuseok = Lunar(year, 8, 15, 9, 50);
    if (seol >= 0) holidays.push_back(Holiday{seol - 1, seol + 1, L"설날", festival});
    if (buddha >= 0) holidays.push_back(Holiday{buddha, buddha, L"부처님오신날", year >= 2023 ? Substitute::Weekend : Substitute::None});
    if (chuseok >= 0) holidays.push_back(Holiday{chuseok - 1, chuseok + 1, L"추석", festival});
    std::map<long long, std::wstring> byDay;
    std::set<long long> overlaps;
    for (const auto& holiday : holidays)
        for (long long day = holiday.first; day <= holiday.last; ++day) {
            auto found = byDay.find(day);
            if (found != byDay.end()) {
                overlaps.insert(day);
                found->second += L" · " + holiday.name;
            } else {
                byDay[day] = holiday.name;
            }
        }
    return AddCalendarHolidays(dates, holidays, byDay, overlaps);
}

}  // namespace otb
