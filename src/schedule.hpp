#pragma once

#include "date_calendar.hpp"
#include "day_count.hpp"
#include "fixed_point.hpp"
#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace bond {

enum class StubRule {
    ShortFront,
    LongFront,
    ShortBack,
    LongBack
};

inline StubRule parse_stub_rule(std::string_view s) {
    if (s == "SHORT_FRONT") return StubRule::ShortFront;
    if (s == "LONG_FRONT")  return StubRule::LongFront;
    if (s == "SHORT_BACK")  return StubRule::ShortBack;
    if (s == "LONG_BACK")   return StubRule::LongBack;
    throw std::invalid_argument("Unknown StubRule: " + std::string(s));
}

struct StepUpRate {
    Date effective_date;
    double coupon_rate; 
};

struct AmortStep {
    Date date;
    double redemption_fraction; 
};

struct CallOption {
    Date call_date;
    double call_price_pct; 
};

struct BondSpec {
    std::string id;
    Date issue_date;
    Date maturity_date;
    Fixed1e6 face_value = Fixed1e6::from_int(1000);
    double coupon_rate = 0.0; 
    int frequency = 2;       
    DayCountConvention day_count = DayCountConvention::ActActICMA;
    BusinessDayConvention bdc = BusinessDayConvention::ModifiedFollowing;
    StubRule stub_rule = StubRule::ShortFront;
    bool end_of_month = false;
    bool accrual_adjusted = false;
    double market_yield = 0.07;        
    double market_clean_price = -1.0;  
    double demand_elasticity = 1.5;   
    double ref_demand_units = 10000.0; 

    std::vector<StepUpRate> step_ups;
    std::vector<AmortStep> amortizations;
    std::vector<CallOption> call_schedule;
};

struct CashFlow {
    Date accrual_start;
    Date accrual_end;
    Date payment_date;
    double dcf = 0.0;
    double coupon_rate_applied = 0.0;
    Fixed1e6 notional_before;
    Fixed1e6 coupon_amount;
    Fixed1e6 principal_amount;
    Fixed1e6 total_amount;
    bool is_front_stub = false;
};

class ScheduleGenerator {
public:
    static std::vector<CashFlow> generate(const BondSpec& spec, const HolidayCalendar& cal) {
        if (spec.maturity_date <= spec.issue_date) {
            throw std::invalid_argument("Maturity date must be strictly after issue date for bond " + spec.id);
        }

        if (spec.frequency == 0) {
            CashFlow cf;
            cf.accrual_start = spec.issue_date;
            cf.accrual_end = spec.maturity_date;
            cf.payment_date = cal.adjust(spec.maturity_date, spec.bdc);
            cf.dcf = DayCounter::year_fraction(spec.issue_date, spec.maturity_date, spec.day_count);
            cf.coupon_rate_applied = 0.0;
            cf.notional_before = spec.face_value;
            cf.coupon_amount = Fixed1e6::from_int(0);
            cf.principal_amount = spec.face_value;
            cf.total_amount = spec.face_value;
            return {cf};
        }

        if (12 % spec.frequency != 0) {
            throw std::invalid_argument("Frequency must divide 12 (1, 2, 3, 4, 6, 12)");
        }
        int step_months = 12 / spec.frequency;
        bool use_eom = spec.end_of_month &&
                       ((spec.stub_rule == StubRule::ShortFront || spec.stub_rule == StubRule::LongFront)
                            ? spec.maturity_date.is_end_of_month()
                            : spec.issue_date.is_end_of_month());

        std::vector<Date> unadj_dates;
        if (spec.stub_rule == StubRule::ShortFront || spec.stub_rule == StubRule::LongFront) {
          
            unadj_dates.push_back(spec.maturity_date);
            int k = 1;
            while (true) {
                Date prev = spec.maturity_date.add_months(-k * step_months, use_eom);
                if (prev <= spec.issue_date) break;
                unadj_dates.push_back(prev);
                ++k;
            }
            if (spec.stub_rule == StubRule::LongFront && unadj_dates.size() >= 2 &&
                unadj_dates.back() != spec.issue_date) {
                unadj_dates.pop_back();
            }
            unadj_dates.push_back(spec.issue_date);
            std::reverse(unadj_dates.begin(), unadj_dates.end());
        } else {
            unadj_dates.push_back(spec.issue_date);
            int k = 1;
            while (true) {
                Date next = spec.issue_date.add_months(k * step_months, use_eom);
                if (next >= spec.maturity_date) break;
                unadj_dates.push_back(next);
                ++k;
            }
            if (spec.stub_rule == StubRule::LongBack && unadj_dates.size() >= 2 &&
                unadj_dates.back() != spec.maturity_date) {
                unadj_dates.pop_back(); 
            }
            unadj_dates.push_back(spec.maturity_date);
        }

        std::vector<CashFlow> flows;
        flows.reserve(unadj_dates.size() - 1);
        Fixed1e6 remaining_notional = spec.face_value;

        for (std::size_t i = 0; i + 1 < unadj_dates.size(); ++i) {
            CashFlow cf;
            cf.accrual_start = spec.accrual_adjusted ? cal.adjust(unadj_dates[i], spec.bdc) : unadj_dates[i];
            cf.accrual_end   = spec.accrual_adjusted ? cal.adjust(unadj_dates[i + 1], spec.bdc) : unadj_dates[i + 1];
            cf.payment_date  = cal.adjust(unadj_dates[i + 1], spec.bdc);

            bool front_stub = (i == 0 && (spec.stub_rule == StubRule::ShortFront || spec.stub_rule == StubRule::LongFront));
            cf.is_front_stub = front_stub;
            cf.dcf = DayCounter::year_fraction(
                cf.accrual_start, cf.accrual_end, spec.day_count,
                cf.accrual_start, cf.accrual_end, spec.frequency, front_stub, use_eom);

            double rate = spec.coupon_rate;
            for (const auto& su : spec.step_ups) {
                if (cf.accrual_start >= su.effective_date) {
                    rate = su.coupon_rate;
                }
            }
            cf.coupon_rate_applied = rate;
            cf.notional_before = remaining_notional;

            double raw_coupon = remaining_notional.to_double() * rate * cf.dcf;
            cf.coupon_amount = Fixed1e6::from_double(raw_coupon);

            
            Fixed1e6 prin = Fixed1e6::from_int(0);
            if (spec.amortizations.empty()) {
                if (i + 2 == unadj_dates.size()) {
                    prin = remaining_notional;
                }
            } else {
                if (i + 2 == unadj_dates.size()) {
                    prin = remaining_notional; 
                } else {
                    for (const auto& am : spec.amortizations) {
                        if (am.date > cf.accrual_start && am.date <= cf.accrual_end) {
                            Fixed1e6 step_prin = Fixed1e6::from_double(spec.face_value.to_double() * am.redemption_fraction);
                            if (step_prin > remaining_notional) step_prin = remaining_notional;
                            prin += step_prin;
                        }
                    }
                }
            }
            cf.principal_amount = prin;
            cf.total_amount = cf.coupon_amount + cf.principal_amount;
            remaining_notional -= prin;
            flows.push_back(cf);
        }
        return flows;
    }
};

} // namespace bond