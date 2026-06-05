#pragma once

#include <chrono>
#include <cstdint>

namespace hft {

struct Timestamp {
    uint64_t nanos_since_epoch{};

    friend auto operator<=>(const Timestamp&, const Timestamp&) = default;
};

// TODO(students): provide a monotonic now() and a steady-clock conversion helper.
Timestamp now() noexcept;

}  // namespace hft
