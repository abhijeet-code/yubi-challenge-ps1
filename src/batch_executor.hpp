#pragma once

#include "pricing_engine.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

namespace bond {

struct BatchBenchmarkStats {
    std::size_t bond_count = 0;
    unsigned threads_used = 1;
    double total_ms = 0.0;
    double throughput_bonds_per_sec = 0.0;
    double p50_ns = 0.0;
    double p95_ns = 0.0;
    double p99_ns = 0.0;
    uint64_t deterministic_digest = 0;
};

class BatchExecutor {
public:
    static uint64_t compute_digest(const std::vector<PricingResult>& results) noexcept {
        uint64_t h = 14695981039346656037ULL; 
        auto mix = [&](const void* ptr, std::size_t n) {
            const auto* bytes = static_cast<const unsigned char*>(ptr);
            for (std::size_t i = 0; i < n; ++i) {
                h ^= static_cast<uint64_t>(bytes[i]);
                h *= 1099511628211ULL;
            }
        };
        for (const auto& r : results) {
            int64_t d = r.dirty_price.raw();
            int64_t a = r.accrued_interest.raw();
            int64_t c = r.clean_price.raw();
            mix(&d, sizeof(d));
            mix(&a, sizeof(a));
            mix(&c, sizeof(c));
            mix(&r.ytm, sizeof(r.ytm));
            mix(&r.modified_duration, sizeof(r.modified_duration));
            mix(&r.convexity, sizeof(r.convexity));
        }
        return h;
    }

    static std::vector<PricingResult> price_batch(
        const std::vector<BondSpec>& bonds,
        const Date& settlement_date,
        const HolidayCalendar& cal,
        const YieldCurve* curve,
        unsigned num_threads,
        BatchBenchmarkStats* stats_out = nullptr
    ) {
        const std::size_t n = bonds.size();
        std::vector<PricingResult> results(n);
        if (n == 0) return results;

        unsigned workers = std::max(1U, std::min<unsigned>(num_threads, static_cast<unsigned>(n)));
        std::vector<double> per_bond_ns(stats_out ? n : 0, 0.0);

        auto t_start = std::chrono::steady_clock::now();

        if (workers == 1) {
            for (std::size_t i = 0; i < n; ++i) {
                auto b0 = std::chrono::steady_clock::now();
                results[i] = BondPricingEngine::price_bond(bonds[i], settlement_date, cal, curve);
                if (stats_out) {
                    auto b1 = std::chrono::steady_clock::now();
                    per_bond_ns[i] = std::chrono::duration<double, std::nano>(b1 - b0).count();
                }
            }
        } else {
            std::vector<std::thread> pool;
            pool.reserve(workers);
            std::size_t chunk = (n + workers - 1) / workers;
            for (unsigned t = 0; t < workers; ++t) {
                std::size_t begin = t * chunk;
                std::size_t end = std::min(n, begin + chunk);
                if (begin >= end) break;
                pool.emplace_back([&, begin, end]() {
                    for (std::size_t i = begin; i < end; ++i) {
                        auto b0 = std::chrono::steady_clock::now();
                        results[i] = BondPricingEngine::price_bond(bonds[i], settlement_date, cal, curve);
                        if (stats_out) {
                            auto b1 = std::chrono::steady_clock::now();
                            per_bond_ns[i] = std::chrono::duration<double, std::nano>(b1 - b0).count();
                        }
                    }
                });
            }
            for (auto& th : pool) th.join();
        }

        auto t_end = std::chrono::steady_clock::now();

        if (stats_out) {
            stats_out->bond_count = n;
            stats_out->threads_used = workers;
            stats_out->total_ms = std::chrono::duration<double, std::milli>(t_end - t_start).count();
            stats_out->throughput_bonds_per_sec =
                (stats_out->total_ms > 0.0) ? (static_cast<double>(n) / (stats_out->total_ms / 1000.0)) : 0.0;
            std::sort(per_bond_ns.begin(), per_bond_ns.end());
            auto pct = [&](double p) {
                std::size_t idx = std::min(n - 1, static_cast<std::size_t>(p * static_cast<double>(n)));
                return per_bond_ns[idx];
            };
            stats_out->p50_ns = pct(0.50);
            stats_out->p95_ns = pct(0.95);
            stats_out->p99_ns = pct(0.99);
            stats_out->deterministic_digest = compute_digest(results);
        }

        return results;
    }
};

} // namespace bond