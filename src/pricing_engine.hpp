#pragma once

#include "market_data.hpp"
#include "schedule.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

namespace bond {

struct PricingResult {
    std::string bond_id;
    Fixed1e6 dirty_price;
    Fixed1e6 accrued_interest;
    Fixed1e6 clean_price;
    double ytm = 0.0;
    double ytw = 0.0;                 // Yield-to-Worst (equals YTM if non-callable)
    double macaulay_duration = 0.0;
    double modified_duration = 0.0;
    double convexity = 0.0;
    double dv01 = 0.0;                // Dollar value of 1 bp per bond
    double yield_price_elasticity = 0.0; // (dP/P) / (dy/y) = -D_mod * y
    double demand_yield_elasticity = 0.0; // (dQ/Q) / (dy/y) = |Ed| * D_mod * y
    double curve_dirty_price = 0.0;
    double z_spread_bps = 0.0;
    int ytm_iterations = 0;
    std::size_t remaining_cashflows = 0;
};

struct DemandBid {
    std::string bidder_id;
    double limit_price; // Clean price limit per bond
    int64_t quantity;   // Number of bonds demanded
};

struct ElasticityReport {
    double point_price_elasticity = 0.0;     // Ed = (dQ/Q) / (dP/P)
    double arc_price_elasticity = 0.0;       // Midpoint arc elasticity across order book
    double clearing_clean_price = 0.0;       // Uniform clearing price for target issue size
    double clearing_ytm = 0.0;               // Corresponding clearing yield
    double spread_impact_bps = 0.0;          // Yield concession vs reference yield
    double bid_to_cover = 0.0;
    int64_t allocated_units = 0;
};

class BondPricingEngine {
public:
    struct DiscountEval {
        double dirty_price = 0.0;
        double dP_dy = 0.0;
        double d2P_dy2 = 0.0;
        double mac_dur = 0.0;
        double mod_dur = 0.0;
        double convexity = 0.0;
    };

    struct RemainingFlow {
        double amount = 0.0;
        double period_exp = 0.0; // Exponent p_k = f * T_k
        double time_years = 0.0; // T_k = p_k / f
    };

    static Fixed1e6 compute_accrued_interest(
        const BondSpec& spec,
        const std::vector<CashFlow>& schedule,
        const Date& settle
    ) {
        if (spec.frequency == 0) return Fixed1e6::from_int(0);
        for (const auto& cf : schedule) {
            if (settle >= cf.accrual_start && settle < cf.accrual_end) {
                if (settle == cf.accrual_start) return Fixed1e6::from_int(0);
                double acc_dcf = DayCounter::year_fraction(
                    cf.accrual_start, settle, spec.day_count,
                    cf.accrual_start, cf.accrual_end, spec.frequency,
                    cf.is_front_stub, spec.end_of_month);
                double ai = cf.notional_before.to_double() * cf.coupon_rate_applied * acc_dcf;
                return Fixed1e6::from_double(ai);
            }
        }
        return Fixed1e6::from_int(0);
    }

    static std::vector<RemainingFlow> build_remaining_flows(
        const BondSpec& spec,
        const std::vector<CashFlow>& schedule,
        const Date& settle,
        int& eff_freq_out
    ) {
        eff_freq_out = (spec.frequency == 0) ? 2 : spec.frequency;
        std::vector<RemainingFlow> rem;
        rem.reserve(schedule.size());

        if (spec.frequency == 0) {
            for (const auto& cf : schedule) {
                if (cf.payment_date > settle) {
                    double t = DayCounter::year_fraction(settle, cf.accrual_end, spec.day_count);
                    rem.push_back(RemainingFlow{cf.total_amount.to_double(), t * eff_freq_out, t});
                }
            }
            return rem;
        }

        double cum_periods = 0.0;
        bool first_found = false;
        for (const auto& cf : schedule) {
            if (cf.payment_date <= settle) continue;
            if (!first_found) {
                first_found = true;
                if (settle <= cf.accrual_start) {
                    double pre = DayCounter::year_fraction(settle, cf.accrual_start, spec.day_count,
                                                           cf.accrual_start, cf.accrual_end,
                                                           eff_freq_out, cf.is_front_stub, spec.end_of_month);
                    cum_periods = (pre + cf.dcf) * static_cast<double>(eff_freq_out);
                } else {
                    double rem_dcf = DayCounter::year_fraction(settle, cf.accrual_end, spec.day_count,
                                                               cf.accrual_start, cf.accrual_end,
                                                               eff_freq_out, cf.is_front_stub, spec.end_of_month);
                    double w = (cf.dcf > 1e-15) ? (rem_dcf / cf.dcf) : 0.0;
                    cum_periods = w * (cf.dcf * static_cast<double>(eff_freq_out));
                }
            } else {
                cum_periods += cf.dcf * static_cast<double>(eff_freq_out);
            }
            rem.push_back(RemainingFlow{
                cf.total_amount.to_double(),
                cum_periods,
                cum_periods / static_cast<double>(eff_freq_out)
            });
        }
        return rem;
    }

    static DiscountEval evaluate_from_yield(
        const std::vector<RemainingFlow>& rem,
        int eff_freq,
        double y
    ) noexcept {
        DiscountEval out{};
        const double f = static_cast<double>(eff_freq);
        const double base = 1.0 + y / f;
        if (base <= 1e-12) {
            out.dirty_price = std::numeric_limits<double>::infinity();
            return out;
        }

        double pv_sum = 0.0;
        double t_pv_sum = 0.0;
        double d2_sum = 0.0;

        for (const auto& rf : rem) {
            double df = std::pow(base, -rf.period_exp);
            double pv = rf.amount * df;
            pv_sum += pv;
            t_pv_sum += rf.time_years * pv;
            d2_sum += pv * rf.period_exp * (rf.period_exp + 1.0);
        }

        out.dirty_price = pv_sum;
        if (pv_sum > 1e-15) {
            out.dP_dy = -t_pv_sum / base;
            out.d2P_dy2 = d2_sum / (f * f * base * base);
            out.mac_dur = t_pv_sum / pv_sum;
            out.mod_dur = out.mac_dur / base;
            out.convexity = out.d2P_dy2 / pv_sum;
        }
        return out;
    }

    // Safeguarded Hybrid Newton-Raphson + Brent/Bisection solver for guaranteed convergence.
    static double solve_ytm(
        const std::vector<RemainingFlow>& rem,
        int eff_freq,
        double target_dirty_price,
        double initial_guess,
        int& iterations_out
    ) {
        const double f = static_cast<double>(eff_freq);
        auto obj = [&](double y) { return evaluate_from_yield(rem, eff_freq, y).dirty_price - target_dirty_price; };

        double lo = std::max(-f + 1e-4, -0.50);
        double hi = 2.00;
        double flo = obj(lo);
        double fhi = obj(hi);

        for (int expand = 0; expand < 12 && flo * fhi > 0.0; ++expand) {
            if (flo < 0.0) {
                lo = std::max(-f + 1e-6, lo - 0.25);
                flo = obj(lo);
            } else {
                hi *= 2.0;
                fhi = obj(hi);
            }
        }
        if (flo * fhi > 0.0) {
            throw std::runtime_error("Failed to bracket YTM root for target dirty price");
        }

        double y = (initial_guess > lo && initial_guess < hi) ? initial_guess : 0.5 * (lo + hi);
        const double price_tol = 1e-12 * std::max(1.0, std::abs(target_dirty_price));
        const double yield_tol = 1e-13;

        for (int iter = 1; iter <= 100; ++iter) {
            iterations_out = iter;
            DiscountEval ev = evaluate_from_yield(rem, eff_freq, y);
            double err = ev.dirty_price - target_dirty_price;

            if (std::abs(err) <= price_tol || (hi - lo) <= yield_tol) {
                return y;
            }
            if (err > 0.0) {
                lo = y;
            } else {
                hi = y;
            }

            bool newton_ok = false;
            if (std::abs(ev.dP_dy) > 1e-18) {
                double y_cand = y - err / ev.dP_dy;
                if (y_cand > lo && y_cand < hi) {
                    y = y_cand;
                    newton_ok = true;
                }
            }
            if (!newton_ok) {
                y = 0.5 * (lo + hi);
            }
        }
        return y;
    }

    static double solve_z_spread(
        const std::vector<RemainingFlow>& rem,
        const YieldCurve& curve,
        double target_dirty_price
    ) {
        auto pv_z = [&](double z) {
            double pv = 0.0;
            for (const auto& rf : rem) {
                pv += rf.amount * curve.discount_factor(rf.time_years, z);
            }
            return pv - target_dirty_price;
        };
        auto dpv_dz = [&](double z) {
            double d = 0.0;
            for (const auto& rf : rem) {
                d -= rf.time_years * rf.amount * curve.discount_factor(rf.time_years, z);
            }
            return d;
        };

        double lo = -0.50, hi = 2.00;
        double flo = pv_z(lo), fhi = pv_z(hi);
        for (int i = 0; i < 8 && flo * fhi > 0.0; ++i) {
            lo -= 0.50;
            hi *= 2.0;
            flo = pv_z(lo);
            fhi = pv_z(hi);
        }
        if (flo * fhi > 0.0) return 0.0;

        double z = 0.0;
        if (z <= lo || z >= hi) z = 0.5 * (lo + hi);
        for (int iter = 0; iter < 100; ++iter) {
            double err = pv_z(z);
            if (std::abs(err) <= 1e-12 * std::max(1.0, target_dirty_price) || (hi - lo) <= 1e-13) {
                return z;
            }
            if (err > 0.0) lo = z; else hi = z;
            double deriv = dpv_dz(z);
            double cand = (std::abs(deriv) > 1e-18) ? (z - err / deriv) : 0.5 * (lo + hi);
            z = (cand > lo && cand < hi) ? cand : 0.5 * (lo + hi);
        }
        return z;
    }

    static PricingResult price_bond(
        const BondSpec& spec,
        const Date& settlement_date,
        const HolidayCalendar& cal,
        const YieldCurve* curve = nullptr
    ) {
        auto schedule = ScheduleGenerator::generate(spec, cal);
        int eff_freq = 2;
        auto rem = build_remaining_flows(spec, schedule, settlement_date, eff_freq);
        Fixed1e6 accrued = compute_accrued_interest(spec, schedule, settlement_date);

        PricingResult res;
        res.bond_id = spec.id;
        res.accrued_interest = accrued;
        res.remaining_cashflows = rem.size();

        if (rem.empty()) {
            res.dirty_price = Fixed1e6::from_int(0);
            res.clean_price = Fixed1e6::from_int(0);
            return res;
        }

        double ytm = spec.market_yield;
        if (spec.market_clean_price > 0.0) {
            double target_dirty = spec.market_clean_price + accrued.to_double();
            ytm = solve_ytm(rem, eff_freq, target_dirty, std::max(0.01, spec.coupon_rate), res.ytm_iterations);
        }

        DiscountEval ev = evaluate_from_yield(rem, eff_freq, ytm);
        res.ytm = ytm;
        res.dirty_price = Fixed1e6::from_double(ev.dirty_price);
        // Exact decomposition invariant: Dirty == Clean + Accrued
        res.clean_price = res.dirty_price - res.accrued_interest;
        res.macaulay_duration = ev.mac_dur;
        res.modified_duration = ev.mod_dur;
        res.convexity = ev.convexity;
        res.dv01 = -ev.dP_dy * 1e-4;
        res.yield_price_elasticity = -ev.mod_dur * ytm;
        res.demand_yield_elasticity = std::abs(spec.demand_elasticity) * ev.mod_dur * ytm;

        res.ytw = ytm;
        if (!spec.call_schedule.empty()) {
            for (const auto& opt : spec.call_schedule) {
                if (opt.call_date <= settlement_date || opt.call_date >= spec.maturity_date) continue;
                std::vector<CashFlow> trunc;
                for (const auto& cf : schedule) {
                    if (cf.payment_date <= opt.call_date) {
                        trunc.push_back(cf);
                    }
                }
                if (!trunc.empty()) {
                    Fixed1e6 rem_par = trunc.back().notional_before;
                    Fixed1e6 call_redemption = Fixed1e6::from_double(rem_par.to_double() * (opt.call_price_pct / 100.0));
                    trunc.back().principal_amount = call_redemption;
                    trunc.back().total_amount = trunc.back().coupon_amount + call_redemption;
                    int cf_freq = 2;
                    auto call_rem = build_remaining_flows(spec, trunc, settlement_date, cf_freq);
                    if (!call_rem.empty()) {
                        int dummy_it = 0;
                        double ytc = solve_ytm(call_rem, cf_freq, res.dirty_price.to_double(), ytm, dummy_it);
                        res.ytw = std::min(res.ytw, ytc);
                    }
                }
            }
        }

        if (curve != nullptr && !curve->empty()) {
            double c_pv = 0.0;
            for (const auto& rf : rem) {
                c_pv += rf.amount * curve->discount_factor(rf.time_years);
            }
            res.curve_dirty_price = c_pv;
            res.z_spread_bps = solve_z_spread(rem, *curve, res.dirty_price.to_double()) * 10000.0;
        }

        return res;
    }

    static ElasticityReport analyze_price_elasticity_of_demand(
        const BondSpec& spec,
        const Date& settlement_date,
        const HolidayCalendar& cal,
        int64_t target_issue_units,
        const std::vector<DemandBid>& order_book
    ) {
        PricingResult base = price_bond(spec, settlement_date, cal);
        auto schedule = ScheduleGenerator::generate(spec, cal);
        int eff_freq = 2;
        auto rem = build_remaining_flows(spec, schedule, settlement_date, eff_freq);

        ElasticityReport rep;
        rep.point_price_elasticity = -std::abs(spec.demand_elasticity);

        if (order_book.empty()) {
            double p0 = base.clean_price.to_double();
            double eta = std::max(1e-6, std::abs(spec.demand_elasticity));
            double ratio = static_cast<double>(target_issue_units) / std::max(1.0, spec.ref_demand_units);
            rep.clearing_clean_price = p0 * std::pow(ratio, -1.0 / eta);
            int iters = 0;
            rep.clearing_ytm = solve_ytm(rem, eff_freq,
                                         rep.clearing_clean_price + base.accrued_interest.to_double(),
                                         base.ytm, iters);
            rep.spread_impact_bps = (rep.clearing_ytm - base.ytm) * 10000.0;
            rep.bid_to_cover = spec.ref_demand_units / std::max(1.0, static_cast<double>(target_issue_units));
            rep.allocated_units = target_issue_units;
            return rep;
        }

        std::vector<DemandBid> sorted = order_book;
        std::sort(sorted.begin(), sorted.end(), [](const DemandBid& a, const DemandBid& b) {
            if (a.limit_price != b.limit_price) return a.limit_price > b.limit_price;
            return a.bidder_id < b.bidder_id;
        });

        int64_t total_demanded = 0;
        for (const auto& b : sorted) total_demanded += b.quantity;
        rep.bid_to_cover = static_cast<double>(total_demanded) / std::max<int64_t>(1, target_issue_units);

        int64_t cum = 0;
        double clear_price = sorted.back().limit_price;
        for (const auto& b : sorted) {
            cum += b.quantity;
            clear_price = b.limit_price;
            if (cum >= target_issue_units) break;
        }
        rep.clearing_clean_price = clear_price;
        rep.allocated_units = std::min(target_issue_units, total_demanded);

        int iters = 0;
        rep.clearing_ytm = solve_ytm(rem, eff_freq,
                                     clear_price + base.accrued_interest.to_double(),
                                     base.ytm, iters);
        rep.spread_impact_bps = (rep.clearing_ytm - base.ytm) * 10000.0;

        double p_hi = sorted.front().limit_price;
        double q_hi = static_cast<double>(sorted.front().quantity);
        double p_lo = sorted.back().limit_price;
        double q_lo = static_cast<double>(total_demanded);
        if (std::abs(p_hi - p_lo) > 1e-12 && (q_lo + q_hi) > 0.0) {
            double pct_dq = (q_lo - q_hi) / (0.5 * (q_lo + q_hi));
            double pct_dp = (p_lo - p_hi) / (0.5 * (p_lo + p_hi));
            rep.arc_price_elasticity = pct_dq / pct_dp;
        }
        return rep;
    }
};

} // namespace bond