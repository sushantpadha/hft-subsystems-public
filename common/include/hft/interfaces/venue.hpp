#pragma once

#include "hft/event.hpp"
#include "hft/interfaces/order_gateway.hpp"

namespace hft {

struct ChildOrder {
    OrderId child_id{};
    OrderId parent_order_id{};
    Symbol symbol{};
    Side side{};
    Price price{};
    Quantity quantity{};
};

class IVenueClient {
public:
    virtual ~IVenueClient() = default;
    virtual SendResult send(const ChildOrder& order) = 0;
};

}  // namespace hft
