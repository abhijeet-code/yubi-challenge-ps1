#pragma once

#include "date_calendar.hpp"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>

namespace bond {

enum class DayCountConvention {
    Thirty360US,   // 30/360 US (Bond Basis / NASD)
    ThirtyE360,    // 30E/360 (Eurobond Basis / ISDA)
    Act360,        // ACT/360 (Money Market)
    Act365F,       // ACT/365 Fixed (Indian Corporate NCDs / T-Bills)
    ActActISDA,    // ACT/ACT ISDA (year-split leap basis)
    ActActICMA     // ACT/ACT ICMA (Rule 251 with notional stub periods)
};

inline DayCountConvention parse_day_count(std::string_view s) {
    if (s == "30/360" || s == "30/360_US") return DayCountConvention::Thirty360US;
    if (s == "30E/360") return DayCountConvention::ThirtyE360;
    if (s == "ACT/360") return DayCountConvention::Act360;
    if (s == "ACT/365F" || s == "ACT/365") return DayCountConvention::Act365F;
    if (s == "ACT/ACT_ISDA") return DayCountConvention::ActActISDA;
    if (s == "ACT/ACT_ICMA" || s == "ACT/ACT") return DayCountConvention::ActActICMA;
    throw std::invalid_argument("Unknown DayCountConvention: " + std::string(s));
}

inline std::string to_string(DayCountConvention dc) {
    switch (dc) {
        case DayCountConvention::Thirty360US: return "30/360_US";
        case DayCountConvention::ThirtyE360:  return "30E/360";
        case DayCountConvention::Act360:      return "ACT/360";
        case DayCountConvention::Act365F:     return "ACT/365F";
        case DayCountConvention::ActActISDA:  return "ACT/ACT_ISDA";
        case DayCountConvention::ActActICMA:  return "ACT/ACT_ICMA";
    }
    return "UNKNOWN";
}

class DayCounter {
public:
    static double year_fraction(
        const Date& d1,
        const Date& d2,
        DayCountConvention conv,
        const Date& ref_start = Date{},
        const Date& ref_end = Date{},
        int frequency = 2,
        bool is_front_stub = true,
        bool eom = false
    ) {
        if (d2 == d1) return 0.0;
        if (d2 < d1) {
            return -year_fraction(d2, d1, conv, ref_start, ref_end, frequency, is_front_stub, eom);
        }

        switch (conv) {
            case DayCountConvention::Act360:
                return static_cast<double>(d2 - d1) / 360.0;

            case DayCountConvention::Act365F:
                return static_cast<double>(d2 - d1) / 365.0;

            case DayCountConvention::Thirty360US: {
                unsigned dd1 = d1.day;
                unsigned dd2 = d2.day;
                if (dd1 == 31) dd1 = 30;
                if (dd2 == 31 && dd1 == 30) dd2 = 30;
                int32_t days = 360 * (d2.year - d1.year) +
                               30 * (static_cast<int>(d2.month) - static_cast<int>(d1.month)) +
                               (static_cast<int>(dd2) - static_cast<int>(dd1));
                return static_cast<double>(days) / 360.0;
            }

            case DayCountConvention::ThirtyE360: {
                unsigned dd1 = std::min(d1.day, 30U);
                unsigned dd2 = std::min(d2.day, 30U);
                int32_t days = 360 * (d2.year - d1.year) +
                               30 * (static_cast<int>(d2.month) - static_cast<int>(d1.month)) +
                               (static_cast<int>(dd2) - static_cast<int>(dd1));
                return static_cast<double>(days) / 360.0;
            }

            case DayCountConvention::ActActISDA: {
                if (d1.year == d2.year) {
                    double denom = Date::is_leap_year(d1.year) ? 366.0 : 365.0;
                    return static_cast<double>(d2 - d1) / denom;
                }
                Date y1_end{d1.year + 1, 1, 1};
                Date y2_start{d2.year, 1, 1};
                double part1 = static_cast<double>(y1_end - d1) / (Date::is_leap_year(d1.year) ? 366.0 : 365.0);
                double whole = static_cast<double>(d2.year - d1.year - 1);
                double part2 = static_cast<double>(d2 - y2_start) / (Date::is_leap_year(d2.year) ? 366.0 : 365.0);
                return part1 + whole + part2;
            }

            case DayCountConvention::ActActICMA: {
                int eff_freq = (frequency <= 0) ? 1 : frequency;
                int step_months = 12 / eff_freq;

                if (ref_start < ref_end) {
                    Date expected_end = ref_start.add_months(step_months, eom);
                    int32_t diff_from_reg = std::abs(ref_end - expected_end);
                    if (diff_from_reg <= 4) {
                        double denom = static_cast<double>(eff_freq) * static_cast<double>(ref_end - ref_start);
                        return static_cast<double>(d2 - d1) / denom;
                    }
                    double total = 0.0;
                    if (is_front_stub) {
                        Date p_end = ref_end;
                        while (p_end > d1) {
                            Date p_start = p_end.add_months(-step_months, eom);
                            Date ov_s = std::max(d1, p_start);
                            Date ov_e = std::min(d2, p_end);
                            if (ov_e > ov_s) {
                                total += static_cast<double>(ov_e - ov_s) /
                                         (static_cast<double>(eff_freq) * static_cast<double>(p_end - p_start));
                            }
                            p_end = p_start;
                        }
                    } else {
                        Date p_start = ref_start;
                        while (p_start < d2) {
                            Date p_end = p_start.add_months(step_months, eom);
                            Date ov_s = std::max(d1, p_start);
                            Date ov_e = std::min(d2, p_end);
                            if (ov_e > ov_s) {
                                total += static_cast<double>(ov_e - ov_s) /
                                         (static_cast<double>(eff_freq) * static_cast<double>(p_end - p_start));
                            }
                            p_start = p_end;
                        }
                    }
                    return total;
                }
                return year_fraction(d1, d2, DayCountConvention::ActActISDA);
            }
        }
        return 0.0;
    }
};

} // namespace bond