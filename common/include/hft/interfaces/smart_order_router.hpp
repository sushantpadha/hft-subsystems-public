#pragma once

#include "hft/fixed_vector.hpp"
#include "hft/ouch_42.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"

namespace hft {

struct ParentOrder {
    Symbol symbol;
    Side side;
    uint32_t qty;
    Price limit_price;                  // exact! SOR is stupid
    TimeInForce tif{TimeInForce::Day};  // Ioc = rn, Day = day
    VenueId venue_id{};
};

class ISmartOrderRouter {
public:
    virtual ~ISmartOrderRouter() = default;
    
    virtual void route_order(
        const ParentOrder& parent,
        FixedVector<protocol::ouch42::EnterOrderMessage, 8>& out_child_orders
    ) = 0;
};

}  // namespace hft
