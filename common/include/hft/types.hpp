#pragma once

#include <array>
#include <cstdint>

namespace hft {

using Symbol   = std::array<char, 8>;
using OrderToken = std::array<char, 14>;
using Price    = int64_t;
using Quantity = uint32_t;
using OrderId  = uint64_t;
using ConnId = uint32_t;
using SeqNo = uint64_t;


struct DepthEntry {
    Price price;
    Quantity qty;
};

enum class Capacity : uint8_t {
    Agency,
    Principal,
    Other
};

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

enum class LiquidityRole : uint8_t {
    Maker,
    Taker
};

enum class CancelReason : uint8_t {
    UserRequest,
    IocExpiry
};

enum class RejectReason : uint8_t {
    BadPrice,
    MarketClosed,
    SizeLimit,
    UnknownOrder
};

using VenueId = uint8_t;
// ! added by grp 1: index into the configured symbol universe
using SymbolId = uint16_t;

}  // namespace hft
