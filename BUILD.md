# Build and Test Guide

## Prerequisites

| Tool | Min version |
|------|-------------|
| CMake | 3.25 |
| GCC or Clang | C++23 support (GCC 13+, Clang 16+) |
| Ninja | any |
| Google Test | fetched automatically by CMake |

On Ubuntu/Debian:

```bash
sudo apt install cmake ninja-build g++-13
```

## Configure and Build

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

Use `-j$(nproc)` to parallelize:

```bash
cmake --build build -j$(nproc)
```

## Running Tests

### All tests (via CTest)

```bash
cd build
ctest --output-on-failure
```

### Strategy tests only (Group 1)

```bash
cd build
ctest -R "MomentumStrategy|MeanReversionStrategy|ImbalanceStrategy|CrossVenueStrategy" --output-on-failure
```

### Individual test binaries

```bash
./build/tests/unit/momentum_tests
./build/tests/unit/mean_reversion_tests
./build/tests/unit/crossvenue_tests
./build/tests/unit/imbalance_tests
```

## Test Suite Overview

| Binary | Framework | Tests | Status |
|--------|-----------|-------|--------|
| `momentum_tests` | GTest | 4 | All pass |
| `mean_reversion_tests` | GTest | 9 | All pass |
| `crossvenue_tests` | GTest | 12 | All pass |
| `imbalance_tests` | GTest | 4 | All pass |
| `unit_tests` | GTest | 18 | **Does not build** — `RiskGateway.cpp` references `Price::ticks` (Group 4 bug) |
| `integration_tests` | GTest | 1 | **Does not build** — same btree + interface mismatch |

### CrossVenue test coverage

`crossvenue_tests` covers:

- Happy path: sustained dislocation fires buy+sell legs
- Reverse direction arb
- Persistence gate (no fire before `PERSIST_MIN` ticks)
- Size gate (no fire below `SIZE_MIN` lots)
- Inactive venue veto
- Normal overlapping books (no false positive)
- In-position latch (no duplicate orders)
- Re-arm after dislocation closes
- Different SymbolIds across venues (cross-venue symbol resolution)
- Three-venue persist gate still holds
- No fire against stale counter-quote (freshness window)
- Per-update latency benchmark (informational)

## Known Issues

**`unit_tests` and `integration_tests` fail to build.** Root cause: `RiskGateway.cpp`
(Group 4) uses `reference_price_.ticks` but `hft::Price` is now `int64_t`, not a struct.
Fix is owned by Group 4. These failures do not affect Group 1 strategy tests.

**`Scenario001.BasicMarketDataToBbo` segfaults** when ctest runs the stale pre-built
integration test binary. The binary predates the current `handle_packet(data, len, VenueId)`
signature. Rebuild is blocked by the Group 4 issue above.

## Build Targets Reference

```
cmake --build build --target trading_firm_strategy    # strategy library only
cmake --build build --target momentum_tests           # single test binary
cmake --build build --target mean_reversion_tests
cmake --build build --target crossvenue_tests
cmake --build build --target imbalance_tests
cmake --build build --target trading_firm_node        # full trading firm binary
cmake --build build --target exchange_node            # exchange binary
```
