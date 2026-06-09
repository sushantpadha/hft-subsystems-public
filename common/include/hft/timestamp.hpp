#pragma once

#include <chrono>
#include <cstdint>

namespace hft {

struct Timestamp {
    uint64_t nanos_since_epoch{};

    friend auto operator<=>(const Timestamp&, const Timestamp&) = default;
};

// TODO(students): provide a monotonic now() and a steady-clock conversion helper.
inline Timestamp now() noexcept {
    using namespace std::chrono;
    return Timestamp{static_cast<uint64_t>(
        duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count())};
}

}  // namespace hft
