#pragma once

#include <array>
#include <cstdint>

namespace hft {

using Symbol   = std::array<char, 8>;
using Price    = int64_t;
using Quantity = uint32_t;
using OrderId  = uint64_t;

enum class Side : uint8_t {
    Buy,
    Sell,
};

enum class TimeInForce : uint8_t {
    Day,
    Ioc,
};

enum class VerdictKind : uint8_t {
    Accept,
    Reject,
};

using VenueId = uint8_t;

}  // namespace hft
