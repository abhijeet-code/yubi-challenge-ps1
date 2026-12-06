#include "../src/batch_executor.hpp"
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

using namespace bond;

namespace {

int g_passed = 0;

void check(bool cond, const std::string& msg) {
    if (!cond) {
        throw std::runtime_error("INVARIANT VIOLATION: " + msg);
    }
    ++g_passed;
}

void test_day_count_conventions() {
    // 1. 30/360 US vs 30E/360
    Date a{2024, 1, 31}, b{2024, 3, 31};
    double us = DayCounter::year_fraction(a, b, DayCountConvention::Thirty360US);
    double eu = DayCounter::year_fraction(a, b, DayCountConvention::ThirtyE360);
    check(std::abs(us - 60.0 / 360.0) < 1e-12, "30/360 US 31-Jan to 31-Mar");
    check(std::abs(eu - 60.0 / 360.0) < 1e-12, "30E/360 31-Jan to 31-Mar");

    Date c{2024, 1, 15}, d{2024, 3, 31};
    double us2 = DayCounter::year_fraction(c, d, DayCountConvention::Thirty360US);
    double eu2 = DayCounter::year_fraction(c, d, DayCountConvention::ThirtyE360);
    check(std::abs(us2 - 76.0 / 360.0) < 1e-12, "30/360 US keeps d2=31 when d1<30");
    check(std::abs(eu2 - 75.0 / 360.0) < 1e-12, "30E/360 caps d2=30 unconditionally");

    // 2. ACT/ACT ISDA across leap boundary (2023 non-leap -> 2024 leap)
    Date s1{2023, 10, 1}, s2{2024, 4, 1};
    double expected_isda = 92.0 / 365.0 + 91.0 / 366.0;
    double got_isda = DayCounter::year_fraction(s1, s2, DayCountConvention::ActActISDA);
    check(std::abs(got_isda - expected_isda) < 1e-12, "ACT/ACT ISDA cross-leap-year split");

    // 3. ACT/365F (Indian NCD standard)
    double a365 = DayCounter::year_fraction(Date{2024, 1, 1}, Date{2024, 7, 1}, DayCountConvention::Act365F);
    check(std::abs(a365 - 182.0 / 365.0) < 1e-12, "ACT/365F exact day count");

    // 4. ACT/ACT ICMA regular semi-annual period is identically 0.5
    Date p1{2024, 2, 29}, p2{2024, 8, 31};
    double icma = DayCounter::year_fraction(p1, p2, DayCountConvention::ActActICMA, p1, p2, 2, true, true);
    check(std::abs(icma - 0.5) < 1e-12, "ACT/ACT ICMA regular period == 1/f");
}

void test_par_bond_and_decomposition_invariants() {
    HolidayCalendar cal; 
    BondSpec b;
    b.id = "PAR_CHECK";
    b.issue_date = Date{2024, 6, 15};
    b.maturity_date = Date{2034, 6, 15};
    b.face_value = Fixed1e6::from_int(1000);
    b.coupon_rate = 0.08;
    b.frequency = 2;
    b.day_count = DayCountConvention::ActActICMA;
    b.bdc = BusinessDayConvention::Unadjusted;
    b.market_yield = 0.08;

    PricingResult r = BondPricingEngine::price_bond(b, Date{2026, 6, 15}, cal);
    check(r.accrued_interest.raw() == 0, "Zero accrued interest on coupon date");
    check(std::abs(r.clean_price.to_double() - 1000.0) < 1e-6, "Par bond prices at exact face value when y == c");
    check(r.dirty_price == r.clean_price + r.accrued_interest, "Exact fixed-point Dirty == Clean + Accrued");

    PricingResult r_mid = BondPricingEngine::price_bond(b, Date{2026, 9, 10}, cal);
    check(r_mid.accrued_interest.raw() > 0, "Positive accrued interest mid-period");
    check(r_mid.dirty_price == r_mid.clean_price + r_mid.accrued_interest, "Mid-period Dirty == Clean + Accrued");
}

void test_price_yield_roundtrip_and_convexity_invariants() {
    HolidayCalendar cal = HolidayCalendar::default_india_us_common();
    BondSpec b;
    b.id = "ROUNDTRIP";
    b.issue_date = Date{2023, 3, 15};
    b.maturity_date = Date{2033, 3, 15};
    b.face_value = Fixed1e6::from_int(1000);
    b.coupon_rate = 0.065;
    b.frequency = 2;
    b.day_count = DayCountConvention::Act365F;

    Date settle{2026, 12, 6};
    const double yields[] = {-0.015, 0.0, 0.035, 0.065, 0.145, 0.35};
    double prev_price = 1e18;
    for (double y : yields) {
        b.market_yield = y;
        b.market_clean_price = -1.0;
        PricingResult forward = BondPricingEngine::price_bond(b, settle, cal);
        check(forward.dirty_price.to_double() < prev_price, "Strict price monotonicity dP/dy < 0");
        check(forward.convexity > 0.0, "Strict positive convexity for bullet bond");
        prev_price = forward.dirty_price.to_double();

        b.market_clean_price = forward.clean_price.to_double();
        PricingResult inv = BondPricingEngine::price_bond(b, settle, cal);
        check(std::abs(inv.ytm - y) < 1e-8, "Price->YTM round-trip accuracy < 1e-8 at y=" + std::to_string(y));

        const double dy = 1e-5;
        b.market_clean_price = -1.0;
        b.market_yield = y - dy;
        double p_up = BondPricingEngine::price_bond(b, settle, cal).dirty_price.to_double();
        b.market_yield = y + dy;
        double p_dn = BondPricingEngine::price_bond(b, settle, cal).dirty_price.to_double();
        double fd_mod_dur = (p_up - p_dn) / (2.0 * dy * forward.dirty_price.to_double());
        check(std::abs(fd_mod_dur - forward.modified_duration) < 1e-4, "Analytical vs finite-diff Modified Duration");
    }
}

void test_amortizing_stepup_callable_and_elasticity() {
    HolidayCalendar cal = HolidayCalendar::default_india_us_common();
    BondSpec b;
    b.id = "STRUCTURED_AMORT_CALL";
    b.issue_date = Date{2025, 1, 15};
    b.maturity_date = Date{2030, 1, 15};
    b.face_value = Fixed1e6::from_int(1000);
    b.coupon_rate = 0.07;
    b.frequency = 2;
    b.day_count = DayCountConvention::Act365F;
    b.market_yield = 0.055; 
    b.step_ups.push_back(StepUpRate{Date{2027, 1, 15}, 0.09});
    b.amortizations = {
        AmortStep{Date{2028, 1, 15}, 0.25},
        AmortStep{Date{2029, 1, 15}, 0.25},
        AmortStep{Date{2030, 1, 15}, 0.50}
    };
    b.call_schedule.push_back(CallOption{Date{2027, 7, 15}, 101.0});

    auto sched = ScheduleGenerator::generate(b, cal);
    Fixed1e6 sum_prin = Fixed1e6::from_int(0);
    for (const auto& cf : sched) sum_prin += cf.principal_amount;
    check(sum_prin == b.face_value, "Amortizing principal redemptions conserve exact 100% notional");

    PricingResult res = BondPricingEngine::price_bond(b, Date{2026, 12, 6}, cal);
    check(res.ytw <= res.ytm + 1e-12, "Yield-to-Worst <= Yield-to-Maturity");

    std::vector<DemandBid> book = {
        {"FUND_A", 1040.0, 10000},
        {"FUND_B", 1025.0, 15000},
        {"FUND_C", 1010.0, 20000}
    };
    auto small_issue = BondPricingEngine::analyze_price_elasticity_of_demand(b, Date{2026, 12, 6}, cal, 12000, book);
    auto large_issue = BondPricingEngine::analyze_price_elasticity_of_demand(b, Date{2026, 12, 6}, cal, 35000, book);
    check(large_issue.clearing_clean_price <= small_issue.clearing_clean_price, "Downward-sloping clearing price");
    check(large_issue.clearing_ytm >= small_issue.clearing_ytm, "Larger supply requires higher or equal clearing yield");
    check(small_issue.arc_price_elasticity < 0.0, "Negative price elasticity of demand");
}

void test_adversarial_fuzz_and_concurrency_determinism() {
    HolidayCalendar cal = HolidayCalendar::default_india_us_common();
    YieldCurve curve({{0.5, 0.065}, {2.0, 0.068}, {5.0, 0.071}, {10.0, 0.073}, {30.0, 0.075}});
    Date settle{2026, 12, 6};

    std::mt19937_64 rng(987654321ULL);
    std::uniform_int_distribution<int> yr_dist(2027, 2065);
    std::uniform_int_distribution<int> mo_dist(1, 12);
    std::uniform_int_distribution<int> dy_dist(1, 28);
    std::uniform_real_distribution<double> cpn_dist(0.0, 0.16);
    std::uniform_real_distribution<double> yld_dist(-0.01, 0.25);
    std::uniform_int_distribution<int> dc_dist(0, 5);
    std::uniform_int_distribution<int> stub_dist(0, 3);
    constexpr int freqs[5] = {0, 1, 2, 4, 12};
    std::uniform_int_distribution<int> fq_dist(0, 4);

    std::vector<BondSpec> fuzz_bonds;
    fuzz_bonds.reserve(2000);
    for (int i = 0; i < 2000; ++i) {
        BondSpec b;
        b.id = "FUZZ_" + std::to_string(i);
        b.issue_date = Date{2022, 2, 28};
        b.maturity_date = Date{yr_dist(rng), static_cast<unsigned>(mo_dist(rng)), static_cast<unsigned>(dy_dist(rng))};
        b.face_value = Fixed1e6::from_int(1000);
        b.frequency = freqs[fq_dist(rng)];
        b.coupon_rate = (b.frequency == 0) ? 0.0 : cpn_dist(rng);
        b.day_count = static_cast<DayCountConvention>(dc_dist(rng));
        b.bdc = BusinessDayConvention::ModifiedFollowing;
        b.stub_rule = static_cast<StubRule>(stub_dist(rng));
        b.end_of_month = (i % 3 == 0);
        b.market_yield = yld_dist(rng);
        fuzz_bonds.push_back(std::move(b));
    }

    BatchBenchmarkStats s1, s2, s4, s8;
    auto r1 = BatchExecutor::price_batch(fuzz_bonds, settle, cal, &curve, 1, &s1);
    auto r2 = BatchExecutor::price_batch(fuzz_bonds, settle, cal, &curve, 2, &s2);
    auto r4 = BatchExecutor::price_batch(fuzz_bonds, settle, cal, &curve, 4, &s4);
    auto r8 = BatchExecutor::price_batch(fuzz_bonds, settle, cal, &curve, 8, &s8);

    check(s1.deterministic_digest == s2.deterministic_digest &&
          s1.deterministic_digest == s4.deterministic_digest &&
          s1.deterministic_digest == s8.deterministic_digest,
          "Bit-exact multi-threaded determinism across 1/2/4/8 threads");

    for (const auto& r : r1) {
        check(std::isfinite(r.ytm) && std::isfinite(r.modified_duration) && std::isfinite(r.convexity),
              "No NaN/Inf across 2,000 adversarial randomized bonds");
        check(r.dirty_price == r.clean_price + r.accrued_interest, "Decomposition invariant on fuzzed bond");
        check(r.dirty_price.raw() > 0, "Positive dirty price on fuzzed bond");
    }
}

} // namespace

int main() {
    try {
        test_day_count_conventions();
        test_par_bond_and_decomposition_invariants();
        test_price_yield_roundtrip_and_convexity_invariants();
        test_amortizing_stepup_callable_and_elasticity();
        test_adversarial_fuzz_and_concurrency_determinism();
        std::cout << "ALL INVARIANT & ADVERSARIAL TESTS PASSED (" << g_passed << " assertions verified).\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "TEST FAILURE: " << ex.what() << "\n";
        return 1;
    }
}