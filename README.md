\# High-Precision Deterministic Bond Pricing Engine (PS-1)



A zero-dependency C++20 fixed-income pricing, risk-sensitivity, and primary-market demand elasticity engine built for bit-exact determinism and high-throughput batch valuation.



\## Architectural Execution Flow



1\. \*\*Market \& Term-Sheet Ingestion (`src/io\_parser.hpp`)\*\*: Dynamically parses yield curves, multi-convention bond term sheets, and institutional order books from CSV without hardcoded lookup tables.

2\. \*\*Calendar \& Schedule Generation (`src/date\_calendar.hpp`, `src/day\_count.hpp`, `src/schedule.hpp`)\*\*: Resolves O(1) Gregorian dates, business-day roll rules, EOM alignment, 6 day-count conventions (`30/360 US`, `30E/360`, `ACT/360`, `ACT/365F`, `ACT/ACT ISDA`, `ACT/ACT ICMA`), step-up coupons, amortizing redemptions, and call schedules.

3\. \*\*Deterministic Valuation \& Elasticity Kernel (`src/fixed\_point.hpp`, `src/pricing\_engine.hpp`)\*\*: Computes Dirty/Clean prices, Accrued Interest, Newton-Brent YTM/YTW/Z-spread, analytical Modified Duration, Convexity, DV01, yield-price elasticity, and primary-market auction clearing.

4\. \*\*Parallel Batch Executor (`src/batch\_executor.hpp`)\*\*: Partitions portfolios across pre-allocated contiguous slots for lock-free scaling with bit-identical output across thread counts.



\## One-Command Execution Routine



\### Via Docker (Pinned Environment)

```bash

docker build -t yubi-bond-engine . \&\& docker run --rm yubi-bond-engine

