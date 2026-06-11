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

// TODO(students): provide a monotonic now() and a steady-clock conversion helper.
inline Timestamp now() noexcept {
    using namespace std::chrono;
    return Timestamp{static_cast<uint64_t>(
        duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count())};
}

inline bool is_fresh(Timestamp stamp, uint64_t threshold_ns) noexcept {
    return (now() - stamp) < threshold_ns;
}

}  // namespace hft
