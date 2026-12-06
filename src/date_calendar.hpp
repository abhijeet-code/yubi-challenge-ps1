#pragma once

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>

namespace bond {

enum class BusinessDayConvention {
    Unadjusted,
    Following,
    ModifiedFollowing,
    Preceding,
    ModifiedPreceding
};

struct Date {
    int year = 1970;
    unsigned month = 1;
    unsigned day = 1;

    static constexpr bool is_leap_year(int y) noexcept {
        return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
    }

    static constexpr unsigned days_in_month(int y, unsigned m) noexcept {
        constexpr unsigned lut[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (m < 1 || m > 12) return 0;
        return (m == 2 && is_leap_year(y)) ? 29U : lut[m - 1];
    }

    static constexpr int32_t days_from_civil(int y, unsigned m, unsigned d) noexcept {
        y -= (m <= 2);
        const int era = (y >= 0 ? y : y - 399) / 400;
        const unsigned yoe = static_cast<unsigned>(y - era * 400);
        const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + static_cast<int>(doe) - 719468;
    }

    static constexpr Date civil_from_days(int32_t z) noexcept {
        z += 719468;
        const int era = (z >= 0 ? z : z - 146096) / 146097;
        const unsigned doe = static_cast<unsigned>(z - era * 146097);
        const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        const int y = static_cast<int>(yoe) + era * 400;
        const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        const unsigned mp = (5 * doy + 2) / 153;
        const unsigned d = doy - (153 * mp + 2) / 5 + 1;
        const unsigned m = mp + (mp < 10 ? 3 : -9);
        return Date{y + (m <= 2), m, d};
    }

    constexpr int32_t serial() const noexcept { return days_from_civil(year, month, day); }

    constexpr int weekday() const noexcept {
        int w = (serial() + 4) % 7;
        return w < 0 ? w + 7 : w;
    }

    constexpr bool is_weekend() const noexcept {
        int w = weekday();
        return w == 0 || w == 6;
    }

    constexpr bool is_end_of_month() const noexcept {
        return day == days_in_month(year, month);
    }

    constexpr Date add_days(int32_t delta) const noexcept {
        return civil_from_days(serial() + delta);
    }

    constexpr Date add_months(int delta_months, bool eom = false) const noexcept {
        int total_months = year * 12 + (static_cast<int>(month) - 1) + delta_months;
        int ny = total_months >= 0 ? total_months / 12 : (total_months - 11) / 12;
        unsigned nm = static_cast<unsigned>(total_months - ny * 12 + 1);
        unsigned max_d = days_in_month(ny, nm);
        unsigned nd = eom ? max_d : std::min(day, max_d);
        return Date{ny, nm, nd};
    }

    constexpr int32_t operator-(const Date& o) const noexcept { return serial() - o.serial(); }
    constexpr bool operator==(const Date& o) const noexcept { return serial() == o.serial(); }
    constexpr bool operator!=(const Date& o) const noexcept { return serial() != o.serial(); }
    constexpr bool operator<(const Date& o) const noexcept { return serial() < o.serial(); }
    constexpr bool operator<=(const Date& o) const noexcept { return serial() <= o.serial(); }
    constexpr bool operator>(const Date& o) const noexcept { return serial() > o.serial(); }
    constexpr bool operator>=(const Date& o) const noexcept { return serial() >= o.serial(); }

    static Date parse(std::string_view s) {
        if (s.size() != 10 || s[4] != '-' || s[7] != '-') {
            throw std::invalid_argument("Invalid ISO date format (expected YYYY-MM-DD): " + std::string(s));
        }
        int y = std::stoi(std::string(s.substr(0, 4)));
        unsigned m = static_cast<unsigned>(std::stoul(std::string(s.substr(5, 2))));
        unsigned d = static_cast<unsigned>(std::stoul(std::string(s.substr(8, 2))));
        if (m < 1 || m > 12 || d < 1 || d > days_in_month(y, m)) {
            throw std::invalid_argument("Invalid calendar date: " + std::string(s));
        }
        return Date{y, m, d};
    }

    std::string to_string() const {
        std::ostringstream oss;
        oss << std::setfill('0') << std::setw(4) << year << '-'
            << std::setw(2) << month << '-' << std::setw(2) << day;
        return oss.str();
    }
};

class HolidayCalendar {
public:
    void add_holiday(const Date& d) { holidays_.insert(d.serial()); }

    bool is_business_day(const Date& d) const noexcept {
        if (d.is_weekend()) return false;
        return holidays_.find(d.serial()) == holidays_.end();
    }

    Date adjust(const Date& d, BusinessDayConvention conv) const noexcept {
        if (conv == BusinessDayConvention::Unadjusted || is_business_day(d)) {
            return d;
        }
        if (conv == BusinessDayConvention::Following || conv == BusinessDayConvention::ModifiedFollowing) {
            Date cur = d;
            while (!is_business_day(cur)) cur = cur.add_days(1);
            if (conv == BusinessDayConvention::ModifiedFollowing && cur.month != d.month) {
                cur = d;
                while (!is_business_day(cur)) cur = cur.add_days(-1);
            }
            return cur;
        }
        Date cur = d;
        while (!is_business_day(cur)) cur = cur.add_days(-1);
        if (conv == BusinessDayConvention::ModifiedPreceding && cur.month != d.month) {
            cur = d;
            while (!is_business_day(cur)) cur = cur.add_days(1);
        }
        return cur;
    }

    static HolidayCalendar default_india_us_common() {
        HolidayCalendar cal;
        for (int y = 2020; y <= 2075; ++y) {
            cal.add_holiday(Date{y, 1, 1});
            cal.add_holiday(Date{y, 1, 26});
            cal.add_holiday(Date{y, 8, 15});
            cal.add_holiday(Date{y, 10, 2});
            cal.add_holiday(Date{y, 12, 25});
        }
        return cal;
    }

private:
    std::unordered_set<int32_t> holidays_;
};

inline BusinessDayConvention parse_bdc(std::string_view s) {
    if (s == "UNADJUSTED" || s == "NONE") return BusinessDayConvention::Unadjusted;
    if (s == "FOLLOWING") return BusinessDayConvention::Following;
    if (s == "MODIFIED_FOLLOWING" || s == "MOD_FOLLOWING") return BusinessDayConvention::ModifiedFollowing;
    if (s == "PRECEDING") return BusinessDayConvention::Preceding;
    if (s == "MODIFIED_PRECEDING") return BusinessDayConvention::ModifiedPreceding;
    throw std::invalid_argument("Unknown BusinessDayConvention: " + std::string(s));
}

} // namespace bond