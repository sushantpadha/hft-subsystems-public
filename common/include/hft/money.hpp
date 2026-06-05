#pragma once

#include <cstdint>

#include "hft/types.hpp"

namespace hft {

// Integer-tick price math. One tick is implementation-defined per venue.
// TODO(students): implement saturating arithmetic and bps conversions.

constexpr Price operator+(Price a, Price b) noexcept { return Price{a.ticks + b.ticks}; }
constexpr Price operator-(Price a, Price b) noexcept { return Price{a.ticks - b.ticks}; }

constexpr int64_t to_ticks(Price p) noexcept { return p.ticks; }

}  // namespace hft
