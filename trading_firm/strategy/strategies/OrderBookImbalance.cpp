#include "OrderBookImbalance.hpp"
#include <iostream>
namespace trading::strategy {

void OrderBookImbalance::on_update(const hft::BookUpdate& u) {
    const auto vid=u.venue_id;
    if (vid >= MAX_VENUES) return;
    const auto* vs=ctx_.states[vid];
    if (!vs) return;
    const auto sid=vs->lookup_symbol(u.symbol);
    if (sid == INVALID_SYMBOL_ID) return;

    const uint32_t idx = hft::book_index(static_cast<uint8_t>(vid), static_cast<uint16_t>(sid));

    if (!ctx_.isActive(vid)) return;

    if (!has_pending_) {
        auto pit = ctx_.net_position_.find(u.symbol);
        const int64_t pos = (pit == ctx_.net_position_.end()) ? 0 : pit->second;

        if (ctx_.persistence_count(idx) >= PERSISTENCE_THRESHOLD &&
            ctx_.imbalance(idx) > ctx_.IMBALANCE_THRESHOLD &&
            ctx_.signed_flow(idx) > FLOW_MIN &&
            pos < MAX_LONG) {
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
                    std::cerr << "[OBI] BUY " << std::string(u.symbol.data(), u.symbol.size())
                              << " @" << parent.limit_price << "\n";
                }
            }
        }
    }
}

}  // namespace trading::strategy