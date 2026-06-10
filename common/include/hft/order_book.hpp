#pragma once

#include <cstddef>
#include <unordered_map>
#include "hft/interfaces/order_book.hpp"
#include "hft/object_pool.hpp"
#include "hft/types.hpp"
#include "hft/external/btree/map.h"

namespace hft {

template <std::size_t N = 1024> // size of pool at each price level
class OrderBook : public IOrderBook<N> {
public:

private:
    struct OrderNode { // price level doubly linked list
        OrderId order_id{};
        Price price{};
        Quantity qty{};
        Side side{};
        typename ObjectPool<OrderNode, N>::Handle prev{};
        typename ObjectPool<OrderNode, N>::Handle next{};
    };

    struct PriceLevel {
        Price price{};
        Quantity qty{};
        typename ObjectPool<OrderNode, N>::Handle head{};
        typename ObjectPool<OrderNode, N>::Handle tail{}; // tail stores latest order
    };

    ObjectPool<OrderNode, N> pool{};
    btree::map<Price, PriceLevel, std::greater<Price>> bids_;
    btree::map<Price, PriceLevel, std::less<Price>> asks_;
    std::unordered_map<OrderId, typename ObjectPool<OrderNode, N>::Handle> orders_; // inefficient, still to implement a cache-friendly hash map
};

}