#pragma once

#include <array>
#include <cstdint>

namespace hft {

struct Symbol {
    std::array<char, 8> value{};

    friend bool operator==(const Symbol&, const Symbol&) = default;
};

struct Price {
    int64_t ticks{};

    friend auto operator<=>(const Price&, const Price&) = default;
};

struct Quantity {
    uint32_t shares{};

    friend auto operator<=>(const Quantity&, const Quantity&) = default;
};

struct OrderId {
    uint64_t value{};

    friend bool operator==(const OrderId&, const OrderId&) = default;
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

// ! added by grp1
struct VenueId {
    uint8_t value{0};
    friend bool operator==(const VenueId &, const VenueId &) = default;
};

// ! added by grp1
struct OrderReferenceNumber
{
    uint64_t value{0};
    friend bool operator==(const OrderReferenceNumber &, const OrderReferenceNumber &) = default;
};

}  // namespace hft
