#pragma once

#include "batch_executor.hpp"
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace bond {

class IOParser {
public:
    static std::vector<std::string> split_csv_line(const std::string& line) {
        std::vector<std::string> cols;
        std::string cur;
        for (char ch : line) {
            if (ch == '\r') continue;
            if (ch == ',') {
                cols.push_back(trim(cur));
                cur.clear();
            } else {
                cur.push_back(ch);
            }
        }
        cols.push_back(trim(cur));
        return cols;
    }

    static YieldCurve load_curve_csv(const std::string& path) {
        std::ifstream in(path);
        if (!in) throw std::runtime_error("Cannot open curve file: " + path);
        std::string line;
        std::getline(in, line); // header
        std::vector<CurveNode> nodes;
        while (std::getline(in, line)) {
            if (trim(line).empty() || line[0] == '#') continue;
            auto cols = split_csv_line(line);
            if (cols.size() < 2) continue;
            nodes.push_back(CurveNode{std::stod(cols[0]), std::stod(cols[1])});
        }
        return YieldCurve(std::move(nodes));
    }

    // Schema:
    // id,issue_date,maturity_date,face_value,coupon_rate,frequency,day_count,bdc,stub_rule,eom,market_yield,market_clean_price,demand_elasticity,ref_demand_units,call_date,call_price_pct
    static std::vector<BondSpec> load_bonds_csv(const std::string& path) {
        std::ifstream in(path);
        if (!in) throw std::runtime_error("Cannot open bonds file: " + path);
        std::string line;
        std::getline(in, line); // header
        std::vector<BondSpec> bonds;
        while (std::getline(in, line)) {
            if (trim(line).empty() || line[0] == '#') continue;
            auto cols = split_csv_line(line);
            if (cols.size() < 12) {
                throw std::runtime_error("Malformed bond CSV row: " + line);
            }
            BondSpec b;
            b.id = cols[0];
            b.issue_date = Date::parse(cols[1]);
            b.maturity_date = Date::parse(cols[2]);
            b.face_value = Fixed1e6::from_double(std::stod(cols[3]));
            b.coupon_rate = std::stod(cols[4]);
            b.frequency = std::stoi(cols[5]);
            b.day_count = parse_day_count(cols[6]);
            b.bdc = parse_bdc(cols[7]);
            b.stub_rule = parse_stub_rule(cols[8]);
            b.end_of_month = (cols[9] == "true" || cols[9] == "1");
            b.market_yield = std::stod(cols[10]);
            b.market_clean_price = cols[11].empty() ? -1.0 : std::stod(cols[11]);
            if (cols.size() > 12 && !cols[12].empty()) b.demand_elasticity = std::stod(cols[12]);
            if (cols.size() > 13 && !cols[13].empty()) b.ref_demand_units = std::stod(cols[13]);
            if (cols.size() > 15 && !cols[14].empty() && !cols[15].empty()) {
                b.call_schedule.push_back(CallOption{Date::parse(cols[14]), std::stod(cols[15])});
            }
            bonds.push_back(std::move(b));
        }
        return bonds;
    }

    // Schema: bidder_id,limit_price,quantity
    static std::vector<DemandBid> load_demand_csv(const std::string& path) {
        std::ifstream in(path);
        if (!in) throw std::runtime_error("Cannot open demand file: " + path);
        std::string line;
        std::getline(in, line); // header
        std::vector<DemandBid> bids;
        while (std::getline(in, line)) {
            if (trim(line).empty() || line[0] == '#') continue;
            auto cols = split_csv_line(line);
            if (cols.size() < 3) continue;
            bids.push_back(DemandBid{cols[0], std::stod(cols[1]), std::stoll(cols[2])});
        }
        return bids;
    }

    static std::string to_json(
        const std::vector<PricingResult>& results,
        const BatchBenchmarkStats& stats,
        const ElasticityReport* elasticity = nullptr
    ) {
        std::ostringstream o;
        o << std::fixed << std::setprecision(6);
        o << "{\n";
        o << "  \"benchmark\": {\n";
        o << "    \"bond_count\": " << stats.bond_count << ",\n";
        o << "    \"threads\": " << stats.threads_used << ",\n";
        o << "    \"total_ms\": " << stats.total_ms << ",\n";
        o << "    \"throughput_bonds_per_sec\": " << stats.throughput_bonds_per_sec << ",\n";
        o << "    \"p50_ns\": " << stats.p50_ns << ",\n";
        o << "    \"p95_ns\": " << stats.p95_ns << ",\n";
        o << "    \"p99_ns\": " << stats.p99_ns << ",\n";
        o << "    \"deterministic_fnv1a_hex\": \"0x" << std::hex << stats.deterministic_digest << std::dec << "\"\n";
        o << "  },\n";
        if (elasticity) {
            o << "  \"demand_elasticity_auction\": {\n";
            o << "    \"point_price_elasticity\": " << elasticity->point_price_elasticity << ",\n";
            o << "    \"arc_price_elasticity\": " << elasticity->arc_price_elasticity << ",\n";
            o << "    \"clearing_clean_price\": " << elasticity->clearing_clean_price << ",\n";
            o << "    \"clearing_ytm\": " << elasticity->clearing_ytm << ",\n";
            o << "    \"spread_impact_bps\": " << elasticity->spread_impact_bps << ",\n";
            o << "    \"bid_to_cover\": " << elasticity->bid_to_cover << ",\n";
            o << "    \"allocated_units\": " << elasticity->allocated_units << "\n";
            o << "  },\n";
        }
        o << "  \"results\": [\n";
        for (std::size_t i = 0; i < results.size(); ++i) {
            const auto& r = results[i];
            o << "    {\"id\": \"" << r.bond_id << "\""
              << ", \"dirty_price\": " << r.dirty_price.to_string(6)
              << ", \"accrued_interest\": " << r.accrued_interest.to_string(6)
              << ", \"clean_price\": " << r.clean_price.to_string(6)
              << ", \"ytm\": " << r.ytm
              << ", \"ytw\": " << r.ytw
              << ", \"mod_duration\": " << r.modified_duration
              << ", \"convexity\": " << r.convexity
              << ", \"dv01\": " << r.dv01
              << ", \"yield_price_elasticity\": " << r.yield_price_elasticity
              << ", \"demand_yield_elasticity\": " << r.demand_yield_elasticity
              << ", \"z_spread_bps\": " << r.z_spread_bps
              << "}" << (i + 1 < results.size() ? "," : "") << "\n";
        }
        o << "  ]\n}\n";
        return o.str();
    }

private:
    static std::string trim(const std::string& s) {
        std::size_t a = s.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) return "";
        std::size_t b = s.find_last_not_of(" \t\r\n");
        return s.substr(a, b - a + 1);
    }
};

} // namespace bond