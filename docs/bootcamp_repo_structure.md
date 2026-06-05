# HFT Bootcamp: Starter Repository Structure

To support 6 teams working on 3 distinct projects (2 teams per project), a unified CMake-based mono-repository layout is established. This allows teams to share common libraries (like networking wrappers, types, and benchmarking clocks) while keeping their team-specific implementations isolated.

The following core infrastructure has been created in your workspace:
*   [CMakeLists.txt](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/CMakeLists.txt) — Root compilation settings (C++20, `-O3 -march=native` optimizations, CPU architecture safety check).
*   [endian.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/endian.hpp) — Endian conversion utilities optimized for little-endian architectures (`x86_64` and `ARM`).
*   [thread_utils.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/thread_utils.hpp) — CPU Thread pinning (affinity) helpers for Linux and macOS.
*   [itch_50.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/itch_50.hpp) — NASDAQ ITCH 5.0 binary protocol message mappings.
*   [ouch_42.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/ouch_42.hpp) — NASDAQ OUCH 4.2 binary protocol message mappings.

---

## Directory Layout

```
hft_bootcamp_2026/
├── CMakeLists.txt              # Root CMake configuration
├── common/                     # Shared utilities
│   └── include/
│       └── hft/
│           ├── endian.hpp      # Big-endian to little-endian converters
│           ├── thread_utils.hpp# Thread pinning / CPU core affinity helper
│           ├── itch_50.hpp     # NASDAQ ITCH 5.0 binary packed messages
│           └── ouch_42.hpp     # NASDAQ OUCH 4.2 binary packed messages
├── simulator/                  # Simulated exchange feed and client systems
│   ├── CMakeLists.txt
│   ├── feed_publisher.cpp      # Publishes simulated UDP ITCH market data
│   └── exchange_gateway.cpp    # Simulates exchange TCP endpoints with custom delays
├── projects/
│   ├── feed_handler/           # Project 1 (Teams A & B)
│   │   ├── CMakeLists.txt
│   │   ├── team_a/             # Team A implementation
│   │   └── team_b/             # Team B implementation
│   ├── risk_gateway/           # Project 2 (Teams C & D)
│   │   ├── CMakeLists.txt
│   │   ├── team_c/             # Team C implementation
│   │   └── team_d/             # Team D implementation
│   └── smart_order_router/     # Project 3 (Teams E & F)
│       ├── CMakeLists.txt
│       ├── team_e/             # Team E implementation
│       └── team_f/             # Team F implementation
```

---

## Technical Highlights

### 1. Endianness Swapping (`x86_64` and `ARM`)
All NASDAQ network protocols are big-endian (network byte order), but development/production environments for modern HFT firms are strictly little-endian (Intel/AMD `x86_64` or Apple/AWS Graviton `ARM`). 

In [endian.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/endian.hpp), we use compiler builtins or standard library features (`std::byteswap` where available) to perform fast registers-level byte swaps. For NASDAQ ITCH's non-standard 48-bit (6-byte) timestamps, we avoid compiler padding issues by parsing them byte-by-byte:

```cpp
inline uint64_t parse_48_bit_ts(const uint8_t* bytes) {
    return (static_cast<uint64_t>(bytes[0]) << 40) |
           (static_cast<uint64_t>(bytes[1]) << 32) |
           (static_cast<uint64_t>(bytes[2]) << 24) |
           (static_cast<uint64_t>(bytes[3]) << 16) |
           (static_cast<uint64_t>(bytes[4]) << 8)  |
           (static_cast<uint64_t>(bytes[5]));
}
```

### 2. Thread Pinning & CPU Affinity
In low-latency trading, we want threads running critical trading loops to remain on the same physical CPU core to prevent context switching overhead and preserve L1/L2 cache warmth. 

In [thread_utils.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/thread_utils.hpp), we wrap OS-specific pinning APIs:
*   On Linux, it uses the standard POSIX `pthread_setaffinity_np`.
*   On macOS, it leverages the Mach scheduler's thread affinity tag system (`THREAD_AFFINITY_POLICY`) to ensure threads sharing data are placed on cores that share caches.

### 3. NASDAQ ITCH 5.0 (Inbound)
Defined in [itch_50.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/itch_50.hpp), using `#pragma pack(push, 1)` to eliminate structure padding. This allows the students' code to map TCP/UDP network byte arrays directly to C++ structs.

### 4. NASDAQ OUCH 4.2 (Outbound)
Defined in [ouch_42.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/ouch_42.hpp), modeling the client order request (`EnterOrderMessage`) and the exchange's execution report (`OrderExecutedMessage`).

---

## Pedagogical Focus for Week 5 Presentations

Since two teams are assigned to each project, here are the recommended focal areas you can give the students to guide their implementations:

*   **Project 1 (Feed Handler)**:
    *   *Team A*: Implement using `epoll` or `kqueue` and standard sequential vectors/binary search.
    *   *Team B*: Implement using `io_uring` and custom pre-allocated memory arenas.
    *   *Showdown*: Microbenchmark parsing throughput (million messages/sec) and L3 book insertion latency under simulated market bursts.
*   **Project 2 (Risk Gateway)**:
    *   *Team C*: Design using standard OOP patterns (e.g., interface-driven risk rule engine with runtime iteration).
    *   *Team D*: Design using template policy assembly (`constexpr`/compile-time rule composition).
    *   *Showdown*: Benchmark nanosecond latency to see how compiler-inlining and static rule resolution outperform dynamic vtables.
*   **Project 3 (Smart Order Router)**:
    *   *Team E*: Use `std::jthread` and async Futures.
    *   *Team F*: Use custom lock-free work-stealing queues.
    *   *Showdown*: Compare overhead when splitting large orders to multiple gateways under high network congestion.
