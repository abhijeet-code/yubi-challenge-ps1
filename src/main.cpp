#include "io_parser.hpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>

using namespace bond;

namespace {

std::vector<BondSpec> generate_stress_portfolio(std::size_t count) {
    std::mt19937_64 rng(20261206ULL); // Deterministic seed for reproducible stress testing
    std::uniform_int_distribution<int> tenor_dist(1, 30);
    std::uniform_real_distribution<double> cpn_dist(0.02, 0.12);
    std::uniform_real_distribution<double> yld_dist(0.01, 0.15);
    std::uniform_int_distribution<int> dc_dist(0, 5);
    constexpr int freqs[4] = {1, 2, 4, 0};
    std::uniform_int_distribution<int> fq_dist(0, 3);

    std::vector<BondSpec> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        BondSpec b;
        b.id = "STRESS_" + std::to_string(i);
        b.issue_date = Date{2024, 1, 15};
        b.maturity_date = Date{2024 + tenor_dist(rng), 7, 15};
        b.face_value = Fixed1e6::from_int(1000);
        b.frequency = freqs[fq_dist(rng)];
        b.coupon_rate = (b.frequency == 0) ? 0.0 : cpn_dist(rng);
        b.day_count = static_cast<DayCountConvention>(dc_dist(rng));
        b.bdc = BusinessDayConvention::ModifiedFollowing;
        b.stub_rule = StubRule::ShortFront;
        b.market_yield = yld_dist(rng);
        b.demand_elasticity = 1.8;
        out.push_back(std::move(b));
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::string bonds_path = "data/sample_bonds.csv";
        std::string curve_path = "data/sample_curve.csv";
        std::string demand_path = "data/sample_demand.csv";
        std::string settle_str = "2026-12-06";
        std::string output_json;
        unsigned threads = std::max(1U, std::thread::hardware_concurrency());
        std::size_t bench_n = 100'000;
        int64_t target_issue_units = 25'000;

        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            auto next = [&]() -> std::string {
                if (i + 1 >= argc) throw std::invalid_argument("Missing value for " + arg);
                return argv[++i];
            };
            if (arg == "--bonds") bonds_path = next();
            else if (arg == "--curve") curve_path = next();
            else if (arg == "--demand") demand_path = next();
            else if (arg == "--settle") settle_str = next();
            else if (arg == "--threads") threads = static_cast<unsigned>(std::stoul(next()));
            else if (arg == "--bench") bench_n = static_cast<std::size_t>(std::stoull(next()));
            else if (arg == "--target-units") target_issue_units = std::stoll(next());
            else if (arg == "--out") output_json = next();
        }

        Date settle = Date::parse(settle_str);
        HolidayCalendar cal = HolidayCalendar::default_india_us_common();
        YieldCurve curve = IOParser::load_curve_csv(curve_path);
        auto bonds = IOParser::load_bonds_csv(bonds_path);
        auto bids = IOParser::load_demand_csv(demand_path);

        BatchBenchmarkStats eval_stats;
        auto results = BatchExecutor::price_batch(bonds, settle, cal, &curve, 1, &eval_stats);

        ElasticityReport auction = BondPricingEngine::analyze_price_elasticity_of_demand(
            bonds.front(), settle, cal, target_issue_units, bids);

        std::cout << "=== High-Precision Bond Pricing Engine Evaluation (Settle: " << settle.to_string() << ") ===\n";
        std::cout << std::left << std::setw(18) << "Bond ID"
                  << std::right << std::setw(13) << "Clean"
                  << std::setw(11) << "Accrued"
                  << std::setw(13) << "Dirty"
                  << std::setw(9) << "YTM%"
                  << std::setw(9) << "YTW%"
                  << std::setw(9) << "ModDur"
                  << std::setw(9) << "Convex"
                  << std::setw(9) << "DV01"
                  << std::setw(9) << "ElastPy"
                  << std::setw(10) << "ZSpd(bp)" << "\n";
        std::cout << std::string(119, '-') << "\n";
        std::cout << std::fixed;
        for (const auto& r : results) {
            std::cout << std::left << std::setw(18) << r.bond_id
                      << std::right << std::setw(13) << r.clean_price.to_string(4)
                      << std::setw(11) << r.accrued_interest.to_string(4)
                      << std::setw(13) << r.dirty_price.to_string(4)
                      << std::setw(9) << std::setprecision(4) << (r.ytm * 100.0)
                      << std::setw(9) << std::setprecision(4) << (r.ytw * 100.0)
                      << std::setw(9) << std::setprecision(4) << r.modified_duration
                      << std::setw(9) << std::setprecision(2) << r.convexity
                      << std::setw(9) << std::setprecision(4) << r.dv01
                      << std::setw(9) << std::setprecision(4) << r.yield_price_elasticity
                      << std::setw(10) << std::setprecision(2) << r.z_spread_bps << "\n";
        }

        std::cout << "\n=== Institutional Primary-Market Demand Elasticity & Auction Clearing (" << bonds.front().id << ") ===\n";
        std::cout << std::setprecision(4)
                  << "  Target Issuance Units   : " << target_issue_units << "\n"
                  << "  Bid-to-Cover Ratio      : " << auction.bid_to_cover << "x\n"
                  << "  Empirical Arc Elasticity: " << auction.arc_price_elasticity << "\n"
                  << "  Clearing Clean Price    : " << auction.clearing_clean_price << "\n"
                  << "  Clearing YTM            : " << (auction.clearing_ytm * 100.0) << "%\n"
                  << "  Issuance Concession     : " << std::setprecision(2) << auction.spread_impact_bps << " bps\n";

        if (bench_n > 0) {
            auto stress_bonds = generate_stress_portfolio(bench_n);
            BatchBenchmarkStats s1, sN;
            (void)BatchExecutor::price_batch(stress_bonds, settle, cal, &curve, 1, &s1);
            (void)BatchExecutor::price_batch(stress_bonds, settle, cal, &curve, threads, &sN);

            std::cout << "\n=== Throughput & Concurrency Determinism Benchmark (" << bench_n << " Randomized Bonds) ===\n";
            std::cout << std::setprecision(2)
                      << "  1-Thread  : " << s1.total_ms << " ms | " << s1.throughput_bonds_per_sec << " bonds/sec"
                      << " | p50=" << s1.p50_ns << "ns p99=" << s1.p99_ns << "ns"
                      << " | Digest=0x" << std::hex << s1.deterministic_digest << std::dec << "\n"
                      << "  " << sN.threads_used << "-Threads : " << sN.total_ms << " ms | " << sN.throughput_bonds_per_sec << " bonds/sec"
                      << " | p50=" << sN.p50_ns << "ns p99=" << sN.p99_ns << "ns"
                      << " | Digest=0x" << std::hex << sN.deterministic_digest << std::dec << "\n"
                      << "  Bit-Exact Parity (1T == " << sN.threads_used << "T): "
                      << (s1.deterministic_digest == sN.deterministic_digest ? "PASS" : "FAIL") << "\n";
        }

        if (!output_json.empty()) {
            std::ofstream out(output_json);
            out << IOParser::to_json(results, eval_stats, &auction);
            std::cout << "\nWrote structured evaluation JSON to " << output_json << "\n";
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "ERROR: " << ex.what() << "\n";
        return 1;
    }
}