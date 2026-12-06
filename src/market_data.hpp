#pragma once

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace bond {

struct CurveNode {
    double tenor_years; // Time in years >= 0
    double zero_rate;   // Continuously compounded zero rate (decimal, e.g., 0.0715 = 7.15%)
};

class YieldCurve {
public:
    YieldCurve() = default;

    explicit YieldCurve(std::vector<CurveNode> nodes) : nodes_(std::move(nodes)) {
        if (nodes_.empty()) {
            throw std::invalid_argument("YieldCurve cannot be empty");
        }
        std::sort(nodes_.begin(), nodes_.end(),
                  [](const CurveNode& a, const CurveNode& b) { return a.tenor_years < b.tenor_years; });
        ln_dfs_.reserve(nodes_.size());
        for (const auto& n : nodes_) {
            ln_dfs_.push_back(-n.zero_rate * n.tenor_years);
        }
    }

    bool empty() const noexcept { return nodes_.empty(); }

    double discount_factor(double t_years, double z_spread = 0.0) const noexcept {
        if (t_years <= 0.0) return 1.0;
        double ln_df = 0.0;
        if (t_years <= nodes_.front().tenor_years) {
            ln_df = -nodes_.front().zero_rate * t_years;
        } else if (t_years >= nodes_.back().tenor_years) {
            // Flat-rate extrapolation beyond last pillar
            ln_df = -nodes_.back().zero_rate * t_years;
        } else {
            auto it = std::lower_bound(
                nodes_.begin(), nodes_.end(), t_years,
                [](const CurveNode& n, double t) { return n.tenor_years < t; });
            std::size_t hi = static_cast<std::size_t>(it - nodes_.begin());
            std::size_t lo = hi - 1;
            double w = (t_years - nodes_[lo].tenor_years) /
                       (nodes_[hi].tenor_years - nodes_[lo].tenor_years);
            ln_df = ln_dfs_[lo] + w * (ln_dfs_[hi] - ln_dfs_[lo]);
        }
        return std::exp(ln_df - z_spread * t_years);
    }

    double zero_rate(double t_years) const noexcept {
        if (t_years <= 1e-12) return nodes_.front().zero_rate;
        return -std::log(discount_factor(t_years)) / t_years;
    }

private:
    std::vector<CurveNode> nodes_;
    std::vector<double> ln_dfs_;
};

} // namespace bond