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
    void add_order(Side side, OrderId order_id, Price price, Quantity qty) override {
        if (side == Side::Buy) add_order_(bids_, side, order_id, price, qty);
        else add_order_(asks_, side, order_id, price, qty);
    }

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

    template <typename T>
    void add_order_(T& tree, Side side, OrderId order_id, Price price, Quantity qty) {
        if (!tree.contains(price)) {
            tree[price] = {price, 0, {}, {}};
        }
        PriceLevel& level = tree[price];
        auto new_node = pool.allocate();
        if (!new_node.valid()) return; // pool unable to allocate
        *pool.deref(new_node) = {order_id, price, qty, side, {}, {}};
        if (level.tail.valid()) {
            pool.deref(new_node)->prev = level.tail;
            pool.deref(level.tail)->next = new_node;
            level.tail = new_node;
        } else {
            level.head = new_node;
            level.tail = new_node;
        }
        level.qty += qty;
        orders_[order_id] = new_node;
    }
};

}