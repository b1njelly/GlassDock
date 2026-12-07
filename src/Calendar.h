#pragma once

#include <array>

namespace gd {

// Reine Kalenderrechnung (gregorianisch, Wochen beginnen am Montag)
[[nodiscard]] constexpr bool IsLeapYear(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

[[nodiscard]] constexpr int DaysInMonth(int year, int month) // month 1..12
{
    constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && IsLeapYear(year) ? 29 : days[month - 1];
}

// 0 = Montag … 6 = Sonntag
[[nodiscard]] constexpr int Weekday(int year, int month, int day)
{
    constexpr int offset[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    const int y = month < 3 ? year - 1 : year;
    const int sunday = (y + y / 4 - y / 100 + y / 400 + offset[month - 1] + day) % 7;
    return (sunday + 6) % 7;
}

// Kalenderwoche nach ISO 8601
[[nodiscard]] constexpr int IsoWeek(int year, int month, int day)
{
    const auto weeksIn = [](int y) {
        return Weekday(y, 1, 1) == 3 || (IsLeapYear(y) && Weekday(y, 1, 1) == 2) ? 53 : 52;
    };
    int dayOfYear = day;
    for (int m = 1; m < month; ++m)
        dayOfYear += DaysInMonth(year, m);
    const int week = (dayOfYear - Weekday(year, month, day) + 9) / 7;
    if (week < 1)
        return weeksIn(year - 1);
    return week > weeksIn(year) ? 1 : week;
}

struct Month
{
    int year = 2000;
    int month = 1; // 1..12
    bool operator==(const Month&) const = default;

    [[nodiscard]] constexpr Month Shift(int delta) const
    {
        const int total = year * 12 + (month - 1) + delta;
        return {total / 12, total % 12 + 1};
    }
};

struct DayCell
{
    Month month;
    int day = 1;
    bool inMonth = false; // gehört zum angezeigten Monat
};

// Sechs Wochen ab dem Montag vor (oder am) Monatsersten
[[nodiscard]] inline std::array<DayCell, 42> MonthGrid(Month shown)
{
    std::array<DayCell, 42> cells{};
    const int lead = Weekday(shown.year, shown.month, 1);
    Month month = lead > 0 ? shown.Shift(-1) : shown;
    int day = lead > 0 ? DaysInMonth(month.year, month.month) - lead + 1 : 1;
    for (DayCell& cell : cells)
    {
        cell = {month, day, month == shown};
        if (++day > DaysInMonth(month.year, month.month))
        {
            day = 1;
            month = month.Shift(1);
        }
    }
    return cells;
}

} // namespace gd
