#pragma once

#include <cstdint>

#include "hft/types.hpp"

namespace hft {

// Integer-tick price math. One tick is implementation-defined per venue.
// TODO(students): implement saturating arithmetic and bps conversions.

//! operator+/- removed: Price=int64_t (built-in), arithmetic is native
constexpr int64_t to_ticks(Price p) noexcept { return p; } //! Price=int64_t directly

}  // namespace hft
