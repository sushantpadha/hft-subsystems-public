#pragma once

#include <cstddef>
#include "hft/event.hpp"
#include "hft/types.hpp"

namespace hft {

struct BBO {
    Price bid_price{};
    Quantity bid_size{};
    Price ask_price{};
    Quantity ask_size{};
};

template <std::size_t N = 1024> // size of pool at each price level
class IOrderBook {
public:
    virtual ~IOrderBook() = default;

    virtual void add_order(Side side, OrderId order_id, Price price, Quantity qty) = 0;
    virtual void cancel_order(OrderId order_id) = 0;
    virtual void execute_order(OrderId order_id, Quantity qty) = 0; // reduces order quantity by qty, removes if 0
    virtual void replace_order(OrderId old_order_id, OrderId new_order_id, Price new_price, Quantity new_qty) = 0;

    virtual BBO get_bbo() = 0;
};

}