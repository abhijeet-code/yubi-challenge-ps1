# High-Precision Deterministic Bond Pricing Engine (PS-1)

![C++20](https://img.shields.io/badge/Standard-C%2B%2B20-00599C?style=flat-square&logo=cplusplus)
![Dependencies](https://img.shields.io/badge/Dependencies-Zero-2EA043?style=flat-square)
![Docker](https://img.shields.io/badge/Image-gcc%3A13.2.0--bookworm-2496ED?style=flat-square&logo=docker)
![Determinism](https://img.shields.io/badge/Parity-Bit--Exact%20FNV--1a-8957E5?style=flat-square)

A zero-dependency C++20 fixed-income pricing, analytical risk-sensitivity, and primary-market demand elasticity engine engineered for **bit-for-bit cross-thread determinism** and **~500k bonds/sec** throughput.

---

## One-Command Execution Routine

### Via Docker (Pinned Production Container)
```bash
docker build -t yubi-bond-engine . && docker run --rm yubi-bond-engine
```

### Local (Linux / macOS / Windows MSYS2)
```bash
make run
```

This single command compiles release binaries with strict IEEE-754 flags (`-O3 -std=c++20 -fno-fast-math -ffp-contract=off`), executes the full invariant and 2,000-bond adversarial fuzz suite, evaluates the sample portfolio and institutional auction order book, runs a 100,000-bond multi-threaded determinism benchmark, and writes `build/eval_output.json`.

---

## Architectural Execution Flow

```mermaid
flowchart LR
    A["Market & Term-Sheet CSVs<br/>(Curves, Bonds, Order Book)"] --> B["Dynamic IO Parser<br/>src/io_parser.hpp"]
    B --> C["Calendar & Schedule Engine<br/>O(1) Civil Dates · 6 Day Counts<br/>Stubs · Step-Ups · Amortizing"]
    C --> D["Deterministic Pricing Kernel<br/>Fixed1e6 Math · Newton-Brent<br/>YTM / YTW / Greeks / Z-Spread"]
    D --> E["Parallel Batch Executor<br/>Contiguous Lock-Free Slots<br/>FNV-1a Parity Digest"]
    D --> F["Demand Elasticity Module<br/>Constant-Elasticity &<br/>Dutch Auction Clearing"]
    E --> G["CLI Tables &<br/>build/eval_output.json"]
    F --> G
```

---

## Verified Performance & Determinism

Measured on **100,000 deterministically seeded multi-convention bonds** (1–30Y tenors, `0/1/2/4x` frequencies, all 6 day-count conventions, log-linear zero curve):

| Execution Mode | Total Time | Throughput | p50 Latency | p99 Latency | FNV-1a Digest | Parity |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **1 Thread** | 1287.94 ms | 77,643 bonds/s | 8,100 ns | 62,300 ns | `0x971abc764aa98d42` | Baseline |
| **8 Threads** | 201.76 ms | **495,647 bonds/s** | 8,100 ns | 60,700 ns | `0x971abc764aa98d42` | **PASS (6.38x)** |

---

## Core Capabilities & Module Map

| Module | Responsibility |
| :--- | :--- |
| `src/fixed_point.hpp` | Overflow-safe `int64_t` micro-unit (`1e-6`) currency arithmetic with `__int128` round-half-to-even (banker's rounding) |
| `src/date_calendar.hpp` | $O(1)$ Gregorian civil-date serial arithmetic, leap-year handling, EOM preservation, holiday calendars, and 5 roll conventions |
| `src/day_count.hpp` | `30/360 US`, `30E/360`, `ACT/360`, `ACT/365F`, `ACT/ACT ISDA` (leap-year split), and `ACT/ACT ICMA` (Rule 251 notional stubs) |
| `src/market_data.hpp` | Log-linear discount-factor yield curve guaranteeing $DF(t) > 0$ and continuous Z-spread solving |
| `src/schedule.hpp` | Cash-flow generator supporting short/long front & back stubs, step-up coupons, amortizing principal, and call schedules |
| `src/pricing_engine.hpp` | Dirty/Clean/Accrued pricing, safeguarded Newton-Brent YTM/YTW/Z-spread, analytical Duration/Convexity/DV01, and demand elasticity auction clearing |
| `src/batch_executor.hpp` | Contiguous static-chunked `std::thread` batch pricer with pre-allocated slots and 64-bit FNV-1a parity hashing |
| `src/io_parser.hpp` | Zero-dependency dynamic CSV loader (zero hardcoded lookup tables) and structured JSON report exporter |
| `tests/test_runner.cpp` | Automated unit, edge-case, mathematical invariant, and 2,000-bond adversarial fuzz suite |

---

## Custom Out-of-Sample Evaluation

Evaluate arbitrary unseen datasets without recompiling:

```bash
./build/bond_engine \
  --bonds path/to/bonds.csv \
  --curve path/to/curve.csv \
  --demand path/to/demand.csv \
  --settle 2026-12-06 \
  --threads 8 \
  --bench 0 \
  --out results.json
```

---

## Verified System Invariants

- **Exact Currency Decomposition:** $\text{Dirty Price} \equiv \text{Clean Price} + \text{Accrued Interest}$ to exact `Fixed1e6` integer parity.
- **Par-Bond Identity:** On coupon dates where $y = c$, $\text{Clean Price} = \text{Face Value}$ and $\text{Accrued Interest} = 0$.
- **Round-Trip & Derivative Parity:** Price $\rightarrow$ YTM inversion accurate to $< 10^{-8}$ across negative ($-1.5\%$) to distressed ($35\%$) yields; analytical Modified Duration verified against central finite differences.
- **Notional Conservation & Callable Bounds:** Amortizing redemptions sum identically to 100% of initial notional; $\text{YTW} \le \text{YTM}$ on callable structures.
- **Cross-Thread Determinism:** Identical 64-bit FNV-1a output digests across 1, 2, 4, and 8 threads over 2,000 randomized adversarial bonds with zero `NaN`/`Inf`.