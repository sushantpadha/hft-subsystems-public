#include "MomentumStrategy.hpp"

#include <algorithm>
#include <iostream>

namespace trading::strategy {

void MomentumStrategy::on_update(const hft::BookUpdate& u) {
    const auto vid=u.venue_id;
    if (vid >= MAX_VENUES) return;
    const auto* vs=ctx_.states[vid];
    if (!vs) return;
    const auto sid=vs->lookup_symbol(u.symbol);
    if (sid == INVALID_SYMBOL_ID) return;

    const uint32_t idx = hft::book_index(static_cast<uint8_t>(vid), static_cast<uint16_t>(sid));

    if(!ctx_.isActive(vid)) return;
    if(!ctx_.roll_slow[idx].full()) return;

    const auto fast = ctx_.fast_ma(idx);
    const auto slow = ctx_.slow_ma(idx);

    auto it = ctx_.net_position_.find(u.symbol);
    const auto pos = (it == ctx_.net_position_.end()) ? 0 : it->second;
    const auto cross = (fast > slow) - (fast < slow);
    if (!has_pending_ && cross > 0 && ctx_.signed_flow(idx) > FLOW_MIN && pos < POSITION_LIMIT) {
        if (router_) {
            hft::ParentOrder parent{};
            parent.symbol      = u.symbol;
            parent.qty         = 10;
            parent.tif         = hft::TimeInForce::Ioc;
            parent.venue_id    = vid;
            parent.side        = hft::Side::Buy;
            parent.limit_price = u.ask_price + DELTA;
            hft::FixedVector<hft::ChildOrder, 16> out_child_orders;
            router_->route_order(parent, out_child_orders);
            if (!out_child_orders.empty()) {
                has_pending_ = true;
                std::cerr << "[MOM] BUY " << std::string(u.symbol.data(), 8)
                          << " qty=10 @" << parent.limit_price << "\n";
            }
        }
    } else if (!has_pending_ && cross < 0 && ctx_.signed_flow(idx) < -FLOW_MIN && pos > -POSITION_LIMIT) {
        if (router_) {
            hft::ParentOrder parent{};
            parent.symbol      = u.symbol;
            parent.qty         = 10;
            parent.tif         = hft::TimeInForce::Ioc;
            parent.venue_id    = vid;
            parent.side        = hft::Side::Sell;
            parent.limit_price = u.bid_price - DELTA;
            hft::FixedVector<hft::ChildOrder, 16> out_child_orders;
            router_->route_order(parent, out_child_orders);
            if (!out_child_orders.empty()) {
                has_pending_ = true;
                std::cerr << "[MOM] SELL " << std::string(u.symbol.data(), 8)
                          << " qty=10 @" << parent.limit_price << "\n";
            }
        }
    }
}

}  // namespace trading::strategy
