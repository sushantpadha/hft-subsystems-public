#pragma once

#include "hft/fixed_vector.hpp"
#include "hft/interfaces/order_book.hpp"

#include <algorithm>
#include <limits>

// ! CLAUDE GEN FOR STUBBING FOR NOW
namespace trading::feed {
namespace itch = hft::protocol::itch50;

template <std::size_t N = 1024> // size of pool at each price level
class SomeBook final : public hft::IOrderBook {
public:
    bool add_order(hft::Side side, hft::OrderId id,
                   hft::Price price, hft::Quantity qty) override {
        if (qty == 0) return;
        orders_.push_back({id, side, price, qty});
    }

    bool cancel_order(hft::OrderId id) override {
        for (std::size_t i = 0; i < orders_.size(); ++i) {
            if (orders_[i].id == id) { orders_.erase_unstable(i); return; }
        }
    }

    ExecutionFill execute_order(hft::OrderId id, hft::Quantity qty) override {
        for (std::size_t i = 0; i < orders_.size(); ++i) {
            if (orders_[i].id != id) continue;
            if (qty >= orders_[i].qty) orders_.erase_unstable(i);
            else orders_[i].qty -= qty;
            return;
        }
    }

    bool replace_order(hft::OrderId old_id, hft::OrderId new_id,
                       hft::Price new_price, hft::Quantity new_qty) override {
        for (auto &o : orders_) {
            if (o.id != old_id) continue;
            o.id    = new_id;
            o.price = new_price;
            o.qty   = new_qty;
            return;
        }
    }

    hft::BBO get_bbo() override {
        hft::BBO bbo{};
        hft::Price best_bid = std::numeric_limits<hft::Price>::min();
        hft::Price best_ask = std::numeric_limits<hft::Price>::max();

        for (const auto &o : orders_) {
            if (o.side == hft::Side::Buy  && o.price > best_bid) best_bid = o.price;
            if (o.side == hft::Side::Sell && o.price < best_ask) best_ask = o.price;
        }
        for (const auto &o : orders_) {
            if (o.side == hft::Side::Buy  && o.price == best_bid) bbo.bid_size += o.qty;
            if (o.side == hft::Side::Sell && o.price == best_ask) bbo.ask_size += o.qty;
        }
        if (bbo.bid_size) bbo.bid_price = best_bid;
        if (bbo.ask_size) bbo.ask_price = best_ask;
        return bbo;
    }

    // Direct depth walk — not on IOrderBook but VenueSlot needs it.
    std::pair<hft::Price, hft::Quantity> depth_at(hft::Side side, int level) const noexcept {
        hft::FixedVector<hft::Price, 64> prices;
        for (const auto &o : orders_) {
            if (o.side != side || o.qty == 0) continue;
            bool seen = false;
            for (std::size_t i = 0; i < prices.size(); ++i)
                if (prices[i] == o.price) { seen = true; break; }
            if (!seen && !prices.full()) prices.push_back(o.price);
        }
        // sort: bids descending, asks ascending
        for (std::size_t i = 1; i < prices.size(); ++i) {
            hft::Price key = prices[i];
            int j = (int)i - 1;
            const bool asc = (side == hft::Side::Sell);
            while (j >= 0 && (asc ? prices[j] > key : prices[j] < key))
                { prices[j+1] = prices[j]; --j; }
            prices[j+1] = key;
        }
        if (level < 0 || (std::size_t)level >= prices.size()) return {hft::Price{}, 0u};
        const hft::Price target = prices[level];
        hft::Quantity total = 0;
        for (const auto &o : orders_)
            if (o.side == side && o.price == target) total += o.qty;
        return {target, total};
    }

private:
    struct Entry {
        hft::OrderId  id{};
        hft::Side     side{};
        hft::Price    price{};
        hft::Quantity qty{};
    };

    hft::FixedVector<Entry, 4096> orders_{};
};

} // namespace trading::feed
