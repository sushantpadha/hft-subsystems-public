#include "CrossVenue.hpp"

#include <iostream>
#include <algorithm>
#include "hft/timestamp.hpp"

namespace trading::strategy {

void CrossVenueStrategy::on_update(const hft::BookUpdate& u) {
    const auto vid=u.venue_id;
    if (vid >= MAX_VENUES) return;
    const auto* vs=ctx_.states[vid];
    if (!vs) return;
    const auto sid=vs->lookup_symbol(u.symbol);
    if (sid == INVALID_SYMBOL_ID) return;

    const uint32_t idx = hft::book_index(static_cast<uint8_t>(vid), static_cast<uint16_t>(sid));
    latest_updates_[idx] = u;

    // Check against all other venues for the same symbol
    for (uint8_t other_vid = 0; other_vid < MAX_VENUES; ++other_vid) {
        if (other_vid == vid) continue;
        if (!ctx_.isActive(other_vid)) continue;
        
        const auto* other_vs = ctx_.states[other_vid];
        if (!other_vs) continue;
        const auto other_sid = other_vs->lookup_symbol(u.symbol);
        if (other_sid == INVALID_SYMBOL_ID) continue;

        const uint32_t other_idx = hft::book_index(other_vid, static_cast<uint16_t>(other_sid));
        const auto& other_u = latest_updates_[other_idx];
        
        if (other_u.symbol != u.symbol) continue;

        if (is_stale(u) || is_stale(other_u)) continue;

        auto& state = st_[idx][other_vid];

        auto pit = ctx_.net_position_.find(u.symbol);
        const int64_t pos = (pit == ctx_.net_position_.end()) ? 0 : pit->second;

        // Current venue bid > Other venue ask (Other venue is lagging)
        if (u.bid_price > other_u.ask_price && other_u.ask_price > 0) {
            if (u.bid_size >= SIZE_MIN && other_u.ask_size >= SIZE_MIN) {
                state.persist_count++;
                if (state.persist_count >= PERSIST_MIN && !state.has_pending && pos < MAX_LONG) {
                    if (router_) {
                        uint32_t trade_qty = std::min(u.bid_size, other_u.ask_size);

                        hft::ParentOrder buy_parent{};
                        buy_parent.symbol      = u.symbol;
                        buy_parent.qty         = trade_qty;
                        buy_parent.tif         = hft::TimeInForce::Ioc;
                        buy_parent.venue_id    = other_vid;
                        buy_parent.side        = hft::Side::Buy;
                        buy_parent.limit_price = other_u.ask_price;
                        hft::FixedVector<hft::ChildOrder, 16> buy_children;

                        hft::ParentOrder sell_parent{};
                        sell_parent.symbol      = u.symbol;
                        sell_parent.qty         = trade_qty;
                        sell_parent.tif         = hft::TimeInForce::Ioc;
                        sell_parent.venue_id    = vid;
                        sell_parent.side        = hft::Side::Sell;
                        sell_parent.limit_price = u.bid_price;
                        hft::FixedVector<hft::ChildOrder, 16> sell_children;

                        router_->route_order(buy_parent, buy_children);
                        router_->route_order(sell_parent, sell_children);
                        state.has_pending = true;
                        if (!buy_children.empty() && !sell_children.empty())
                            std::cerr << "[CV] ARB BUY@v" << (int)other_vid
                                      << " SELL@v" << (int)vid
                                      << " " << std::string(u.symbol.data(), 8)
                                      << " qty=" << buy_parent.qty << "\n";
                    }
                }
            } else {
                state.persist_count = 0;
            }
        }

        // Other venue bid > Current venue ask (Current venue is lagging)
        else if (other_u.bid_price > u.ask_price && u.ask_price > 0) {
            if (other_u.bid_size >= SIZE_MIN && u.ask_size >= SIZE_MIN) {
                state.persist_count++;
                if (state.persist_count >= PERSIST_MIN && !state.has_pending && pos < MAX_LONG) {
                    if (router_) {
                        uint32_t trade_qty = std::min(other_u.bid_size, u.ask_size);

                        hft::ParentOrder buy_parent{};
                        buy_parent.symbol      = u.symbol;
                        buy_parent.qty         = trade_qty;
                        buy_parent.tif         = hft::TimeInForce::Ioc;
                        buy_parent.venue_id    = vid;
                        buy_parent.side        = hft::Side::Buy;
                        buy_parent.limit_price = u.ask_price;
                        hft::FixedVector<hft::ChildOrder, 16> buy_children;

                        hft::ParentOrder sell_parent{};
                        sell_parent.symbol      = u.symbol;
                        sell_parent.qty         = trade_qty;
                        sell_parent.tif         = hft::TimeInForce::Ioc;
                        sell_parent.venue_id    = other_vid;
                        sell_parent.side        = hft::Side::Sell;
                        sell_parent.limit_price = other_u.bid_price;
                        hft::FixedVector<hft::ChildOrder, 16> sell_children;

                        router_->route_order(buy_parent, buy_children);
                        router_->route_order(sell_parent, sell_children);
                        state.has_pending = true;
                        if (!buy_children.empty() && !sell_children.empty())
                            std::cerr << "[CV] ARB BUY@v" << (int)vid
                                      << " SELL@v" << (int)other_vid
                                      << " " << std::string(u.symbol.data(), 8)
                                      << " qty=" << buy_parent.qty << "\n";
                    }
                }
            } else {
                state.persist_count = 0;
            }
        } else {
            state.persist_count = 0;
            state.has_pending = false;
        }
    }
}

}  // namespace trading::strategy