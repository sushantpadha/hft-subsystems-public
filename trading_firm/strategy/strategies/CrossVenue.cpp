#include "CrossVenue.hpp"

#include <iostream>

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
        
        const uint32_t other_idx = hft::book_index(other_vid, static_cast<uint16_t>(sid));
        const auto& other_u = latest_updates_[other_idx];
        
        // Ensure other_u is initialized with the correct symbol
        if (other_u.symbol != u.symbol) continue;

        // Condition 1: Current venue bid > Other venue ask (Other venue is lagging)
        if (u.bid_price > other_u.ask_price && other_u.ask_price > 0) {
            if (u.bid_size >= SIZE_MIN && other_u.ask_size >= SIZE_MIN) {
                st_[idx].persist_count++;
                if (st_[idx].persist_count >= PERSIST_MIN && !st_[idx].in_pos) {
                    if (router_) {
                        hft::ParentOrder parent{};
                        parent.symbol = u.symbol;
                        parent.qty = 10;
                        parent.tif = hft::TimeInForce::Ioc;
                        parent.venue_id = other_vid; // Buy lagging venue
                        parent.side = hft::Side::Buy;
                        parent.limit_price = other_u.ask_price;
                        hft::FixedVector<hft::ChildOrder, 16> out_child_orders;
                        std::cout << "[Arb] Detected dislocation. Buying lagging venue " << (int)other_vid 
                                  << " for " << std::string(u.symbol.data(), u.symbol.size()) 
                                  << " at price " << parent.limit_price << "\n";
                        router_->route_order(parent, out_child_orders);
                    }
                    st_[idx].in_pos = true;
                }
            } else {
                st_[idx].persist_count = 0;
            }
        }
        
        // Condition 2: Other venue bid > Current venue ask (Current venue is lagging)
        else if (other_u.bid_price > u.ask_price && u.ask_price > 0) {
            if (other_u.bid_size >= SIZE_MIN && u.ask_size >= SIZE_MIN) {
                st_[idx].persist_count++;
                if (st_[idx].persist_count >= PERSIST_MIN && !st_[idx].in_pos) {
                    if (router_) {
                        hft::ParentOrder parent{};
                        parent.symbol = u.symbol;
                        parent.qty = 10;
                        parent.tif = hft::TimeInForce::Ioc;
                        parent.venue_id = vid; // Buy lagging venue
                        parent.side = hft::Side::Buy;
                        parent.limit_price = u.ask_price;
                        hft::FixedVector<hft::ChildOrder, 16> out_child_orders;
                        std::cout << "[Arb] Detected dislocation. Buying lagging venue " << (int)vid 
                                  << " for " << std::string(u.symbol.data(), u.symbol.size()) 
                                  << " at price " << parent.limit_price << "\n";
                        router_->route_order(parent, out_child_orders);
                    }
                    st_[idx].in_pos = true;
                }
            } else {
                st_[idx].persist_count = 0;
            }
        } else {
            // Dislocation closed or not present
            st_[idx].persist_count = 0;
            if (u.bid_price <= other_u.ask_price && u.ask_price >= other_u.bid_price) {
                st_[idx].in_pos = false;
            }
        }
    }
}

}  // namespace trading::strategy