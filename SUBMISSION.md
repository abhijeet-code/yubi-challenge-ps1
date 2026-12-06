**Submission Header:** Problem 1 — High-Precision Bond Pricing Engine  
**Candidate Name:** Abhijeet Dubey  
**Institution & Roll Identifier:** VIT Bhopal | 23BAI11308  
**GitHub Repository Link:** [[GITHUB_REPO_URL](https://github.com/abhijeet-code/yubi-challenge-ps1.git)]  
**Target Commit Hash:** ec4ca791ffda7d8e3f4363335b59b1df1dfff2fc 

## 1. Problem Definition
Institutional fixed-income platforms require deterministic, high-throughput valuation across heterogeneous debt instruments without floating-point drift or convention ambiguity. Standard pricing stacks often trade bit-level reproducibility for scripting convenience or mishandle irregular market conventions. This engine solves dynamic valuation of complex bond term sheets against live yield curves—enforcing exact day-count and roll rules, computing analytical risk sensitivities, and quantifying primary-market price elasticity of demand under concurrent workloads.

## 2. Solution Approach with usecase
**User Workflow:**
1. Supply a zero-rate curve (`sample_curve.csv`), multi-convention bond term sheets (`sample_bonds.csv`), and institutional auction bids (`sample_demand.csv`).
2. Execute one command (`docker build -t yubi-bond-engine . && docker run --rm yubi-bond-engine` or `make run`).
3. The engine verifies all mathematical invariants, generates cash-flow schedules, computes Clean/Dirty prices, Accrued Interest, YTM/YTW, Greeks, and Z-spreads, clears the auction book to quantify issuance yield concession, benchmarks 100,000 bonds across 1 vs. N threads, and writes `build/eval_output.json`.

**Decision Trade-Off & Rationale:** Implemented in zero-dependency C++20 rather than Python/QuantLib bindings to eliminate interpreter overhead, GC pauses, and unpinned package drift—guaranteeing reproducible containerized builds (`gcc:13.2.0-bookworm`) and microsecond pricing latency.

## 3. User Interface Design wherever applicable
A zero-setup CLI (`src/main.cpp`) accepting custom CSV datasets, settlement dates, thread counts, and benchmark sizes. Prints aligned valuation tables, auction clearing summaries, and FNV-1a determinism checks to stdout while exporting structured JSON (`src/io_parser.hpp`) for automated pipelines.

## 4. System Architecture & Technical Approach
**Mathematical Formulation:**
- **Valuation:** Dirty price $P(y)=\sum_k CF_k(1+y/f)^{-p_k}$ using Street convention period exponents $p_k$ and exact accrual fractions.
- **Greeks & Elasticity:** Analytical Modified Duration $D_{\text{mod}}=-P'(y)/P$, Convexity $C=P''(y)/P$, $\text{DV01}=-P'(y)\cdot10^{-4}$, and Yield-Price Elasticity $\varepsilon_{P,y}=-D_{\text{mod}}y$.
- **Curves & Demand:** Log-linear discount-factor interpolation ($DF(t)=e^{-r(t)t}$) ensuring $DF(t)>0$ and Z-spread solving; constant-elasticity demand $Q(P)=Q_0(P/P_0)^{-\eta}$ ($E_{Q,y}=|\eta|D_{\text{mod}}y$) paired with uniform-price Dutch-auction clearing and midpoint arc elasticity.

**Data Structures & Runtime Primitives:**
- `Fixed1e6` (`src/fixed_point.hpp`): Scaled `int64_t` micro-units ($10^{-6}$, $\pm9.22\text{T}$ notional) with `__int128` banker's rounding eliminating currency drift.
- `Date`/`DayCounter`: $O(1)$ Gregorian civil serials avoiding OS timezone state; implements `30/360 US`, `30E/360`, `ACT/360`, `ACT/365F`, `ACT/ACT ISDA`, and `ACT/ACT ICMA`.
- **Solvers & Concurrency:** Safeguarded Newton-Raphson + bisection converging in 4–7 iterations ($10^{-12}$ tolerance); static-chunked `std::thread` batching (`src/batch_executor.hpp`) writing into pre-allocated slots with zero lock contention.

## 5. Invariants, Concurrency & Edge Conditions
**Guaranteed Invariants (`tests/test_runner.cpp`):**
- Exact fixed-point decomposition: $\text{Dirty}\equiv\text{Clean}+\text{Accrued}$.
- Par identity: On coupon dates with $y=c$, $\text{Clean}=\text{Face}$ and $\text{Accrued}=0$.
- Monotonicity & Parity: $dP/dy<0$, positive bullet convexity, analytical vs. finite-difference duration match, and Price-to-YTM round-trip accuracy $<10^{-8}$ across $-1.5\%$ to $35\%$ yield.
- Conservation & Determinism: Amortizing principal sums identically to initial notional; 64-bit FNV-1a digests match bit-for-bit across 1, 2, 4, and 8 threads.

**Targeted Edge Cases:** Feb 29 EOM rolls, cross-leap ISDA splits, ICMA Rule 251 stubs, zero-coupons, step-ups, callable YTW, and 2,000 adversarial randomized bonds checked for zero NaN/Inf.

## 6. Empirical Benchmarks & Performance Metrics
*Environment: Intel Core i3-N305 / 8 Logical Cores / Windows 11 (MinGW-w64 `g++ -O3 -std=c++20 -fno-fast-math -ffp-contract=off`). Baseline: 100,000 deterministically seeded multi-convention bonds (1–30Y tenors, 0/1/2/4x frequencies, 6 day-counts, log-linear zero curve).*

| Threads | Total (ms) | Throughput (bonds/s) | p50 (ns) | p99 (ns) | Parity |
| :--- | :---: | :---: | :---: | :---: | :---: |
| 1 | 1287.94 | 77,643 | 8100 | 62300 | Baseline (`0x971abc764aa98d42`) |
| 8 | 201.76 | 495,647 | 8100 | 60700 | **PASS (6.38x, Bit-Exact)** |

## 7. Trade-Off Analysis & Scalability Limits
- **Determinism vs. SIMD:** Disabled `-ffast-math` and FMA contraction (`-ffp-contract=off`) for cross-architecture bit-exactness, sacrificing ~15–20% peak floating-point throughput for auditability.
- **10x Scale Bottlenecks & Remediation:** At $10^6+$ bonds/batch, CSV parsing and per-bond `std::vector<CashFlow>` heap allocations saturate memory bandwidth. Remediation: thread-local arena allocators for scratch schedules, memory-mapped columnar inputs (Arrow/Parquet), and Structure-of-Arrays (SoA) cash-flow layouts for deterministic SIMD discounting.

## 8. AI Assistance Audit Log (Mandatory)
- **Tools Utilized:** Gemini — used for architectural trade-off research, fixed-income convention cross-checking, C++20 boilerplate acceleration, synthetic test drafting, and documentation polish.
- **Flawed Logic Diagnosed & Fixed:** An AI-suggested `ACT/ACT ICMA` helper divided actual days by `frequency * (accrual_end - accrual_start)` across all periods. On irregular short/long front stubs, this erroneously forced every stub fraction to $1/f$ regardless of actual stub length, skewing stub coupons and accrued interest. **Diagnosis & Fix:** Replaced it with ICMA Rule 251 notional regular-period stepping anchored to the regular coupon boundary (`src/day_count.hpp`), accumulating fractional overlaps and validating against irregular stub cases.