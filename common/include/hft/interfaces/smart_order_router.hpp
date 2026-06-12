#pragma once

#include <optional>
#include "hft/fixed_vector.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"

namespace hft {

struct ParentOrder {
    Symbol symbol;
    Side side;
    Quantity qty;
    Price limit_price;                  // exact! SOR is stupid
    TimeInForce tif{TimeInForce::Day};  // Ioc = rn, Day = day
    VenueId venue_id{};
};

class ISmartOrderRouter {
public:
    virtual ~ISmartOrderRouter() = default;

    virtual std::optional<ChildOrder> lookup_and_claim(OrderReferenceNumber orn) = 0;
    virtual std::optional<OrderReferenceNumber> get_orn_for_token(const OrderToken& token) = 0;

    virtual void route_order(
        const ParentOrder& parent,
        FixedVector<ChildOrder, 16>& out_child_orders
    ) = 0;
    virtual void route_order(
        const CancelOrder& parent,
        FixedVector<CancelOrder, 16>& out_child_orders
    ) = 0;
};

}  // namespace hft
