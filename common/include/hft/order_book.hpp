#pragma once

#include <cstddef>
#include <unordered_map>
#include <algorithm>
#include "hft/interfaces/order_book.hpp"
#include "hft/object_pool.hpp"
#include "hft/types.hpp"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wclass-memaccess"
#pragma GCC diagnostic ignored "-Wdeprecated-copy"
#pragma GCC diagnostic ignored "-Warray-bounds"
#include "hft/external/btree/map.h"
#pragma GCC diagnostic pop

namespace trading::feed { class VenueSlot; }

namespace hft {

template <std::size_t N = 1024> // size of pool
class OrderBook : public IOrderBook {
public:
    /** 
     * Adds an order to the order book.
     * Returns false when order_id already there
     * or unable to allocate on the object pool.
     */
    bool add_order(Side side, OrderId order_id, Price price, Quantity qty) override {
        if (orders_.contains(order_id)) return false;
        if (side == Side::Buy) return add_order_(bids_, side, order_id, price, qty);
        else return add_order_(asks_, side, order_id, price, qty);
    }

    /**
     * Cancels an order be removing it from the order book.
     * Returns false when order_id not present.
     */
    bool cancel_order(OrderId order_id) override {
        auto it = orders_.find(order_id);
        if (it == orders_.end()) return false;
        auto node_handle = it->second;
        OrderNode* node = pool.deref(node_handle);
        orders_.erase(it);
        if (node->side == Side::Buy) return cancel_order_(bids_, node, node_handle);
        else return cancel_order_(asks_, node, node_handle);
    }

    /**
     * Executes <= qty volume of the order.
     * Deletes the order from the order book if volume drops to
     * zero on execution.
     * Returns an invalid ExecutionFill when order_id not present.
     */
    ExecutionFill execute_order(OrderId order_id, Quantity qty) override {
        auto it = orders_.find(order_id);
        if (it == orders_.end()) return ExecutionFill{};
        auto node_handle = it->second;
        OrderNode* node = pool.deref(node_handle);
        if (node->side == Side::Buy) return execute_order_(bids_, order_id, qty, Side::Sell, node, node_handle, it);
        else return execute_order_(asks_, order_id, qty, Side::Buy, node, node_handle, it);
    }

    /**
     * Removes the order with old_order_id, adds an order with new_order_id.
     * Return sfalse when old_order_id not present,
     * new_order_id already present or
     * an issue during cancellation/addition.
     */
    bool replace_order(OrderId old_order_id, OrderId new_order_id, Price new_price, Quantity new_qty) override {
        auto it = orders_.find(old_order_id);
        if (it == orders_.end()) return false;
        if (new_order_id != old_order_id && orders_.contains(new_order_id)) return false;
        auto node_handle = it->second;
        OrderNode* node = pool.deref(node_handle);
        Side side = node->side;
        orders_.erase(it);
        bool flag =  (node->side == Side::Buy) ? cancel_order_(bids_, node, node_handle)
                                                : cancel_order_(asks_, node, node_handle);
        if (!flag) return false;
        return add_order(side, new_order_id, new_price, new_qty);
    }

    /**
     * Returns the BBO.
     * Returns 0 for non-existent orders.
     */
    BBO get_bbo() override {
        BBO res{};
        if (!bids_.empty()) {
            PriceLevel level = bids_.begin()->second;
            res.bid_price = level.price;
            res.bid_size = level.qty;
        }
        if (!asks_.empty()) {
            PriceLevel level = asks_.begin()->second;
            res.ask_price = level.price;
            res.ask_size = level.qty;
        }
        return res;
    }

    OrderId front_order_id(Side side) override{
        if(side == Side::Buy){
            if(bids_.empty()) return 0;
            auto head = bids_.begin()->second.head;

            if(!head.valid()) return 0;
            return pool.deref(head)->order_id;
        }

        if(asks_.empty()) return 0;
        auto head = asks_.begin()->second.head;

        if(!head.valid()) return 0;
        return pool.deref(head)->order_id;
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
    bool add_order_(T& tree, Side side, OrderId order_id, Price price, Quantity qty) {
        auto new_node = pool.allocate();
        if (!new_node.valid()) return false; // pool unable to allocate
        if (!tree.contains(price)) {
            tree[price] = {price, 0, {}, {}};
        }
        PriceLevel& level = tree[price];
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
        return true;
    }

    template <typename T>
    bool cancel_order_(T& tree, OrderNode* node, typename ObjectPool<OrderNode, N>::Handle node_handle) {
        auto it = tree.find(node->price);
        if (it == tree.end()) return false;
         PriceLevel& level = it->second;
        if (node->prev.valid()) {
            pool.deref(node->prev)->next = node->next;
        } else {
            level.head = node->next;
        }
        if (node->next.valid()) {
            pool.deref(node->next)->prev = node->prev;
        } else {
            level.tail = node->prev;
        }
        level.qty -= node->qty;
        pool.release(node_handle);
        if (!level.head.valid()) tree.erase(it);
        return true;
    }

    template <typename T, typename I>
    ExecutionFill execute_order_(T& tree, OrderId /*order_id*/, Quantity qty, Side aggr, OrderNode* node, typename ObjectPool<OrderNode, N>::Handle node_handle, I order_iter) {
        auto it = tree.find(node->price);
        if (it == tree.end()) return ExecutionFill{};
        PriceLevel& level = it->second;
        Quantity exec = std::min(node->qty, qty);
        level.qty -= exec;
        node->qty -= exec;
        ExecutionFill res{level.price, exec, aggr};
        if (node->qty == 0) {
            cancel_order_(tree, node, node_handle);
            orders_.erase(order_iter);
        }
        return res;
    }

    friend class trading::feed::VenueSlot;
};

}