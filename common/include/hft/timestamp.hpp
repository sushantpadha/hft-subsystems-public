#pragma once

#include <chrono>
#include <cstdint>

namespace hft {

// ! added by grp1
using Timestamp = uint64_t;

// monotonic due to steady_clock
inline Timestamp now() noexcept {
    return static_cast<Timestamp>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
        .count());
}

// Convert an absolute nanosecond timestamp (e.g. from now()) into nanoseconds
// since midnight — the NASDAQ ITCH 5.0 convention, which fits the 48-bit field.
inline uint64_t ns_since_midnight(Timestamp ts) noexcept {
    constexpr uint64_t ns_per_day = 86'400'000'000'000ULL;
    return ts % ns_per_day;
}

inline bool is_fresh(Timestamp stamp, uint64_t threshold_ns) noexcept {
    return (now() - stamp) < threshold_ns;
}

}  // namespace hft
