#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <functional>

namespace hft {

using Symbol   = std::array<char, 8>;
using OrderToken = std::array<char, 14>;
using Price    = int64_t;
using Quantity = uint32_t;
using OrderId  = uint64_t;
using ConnId = uint32_t;
using SeqNo = uint64_t;

using ChildOrderId = uint64_t;
using OrderReferenceNumber = uint64_t;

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

namespace std {

template<> struct hash<hft::Symbol> {
    size_t operator()(const hft::Symbol& s) const noexcept {
        uint64_t v; std::memcpy(&v, s.data(), 8);
        return std::hash<uint64_t>{}(v);
    }
};

template<> struct hash<hft::OrderToken> {
    size_t operator()(const hft::OrderToken& t) const noexcept {
        uint64_t a, b = 0;
        std::memcpy(&a, t.data(),     8);
        std::memcpy(&b, t.data() + 8, 6);
        return std::hash<uint64_t>{}(a) ^ (std::hash<uint64_t>{}(b) * 2654435761ULL);
    }
};

}  // namespace std
