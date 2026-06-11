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

    if(!ctx_.isActive(vid)) return;
    
    if(!st_[idx].in_pos){
        if(ctx_.persistence_count(idx)>=PERSISTENCE_THRESHOLD && ctx_.imbalance(idx)>ctx_.IMBALANCE_THRESHOLD && ctx_.signed_flow(idx)>FLOW_MIN){
            if(router_){
                hft::ParentOrder parent{};
                parent.symbol = u.symbol;
                parent.qty = 10;
                parent.tif = hft::TimeInForce::Ioc;
                parent.venue_id = vid;
                parent.side = hft::Side::Buy;
                parent.limit_price = u.ask_price+DELTA;
                hft::FixedVector<hft::ChildOrder, 16> out_child_orders;
                std::cout << "Placing Buy Order for " << std::string(u.symbol.data(), u.symbol.size()) << " at price " << parent.limit_price << "\n";
                router_->route_order(parent, out_child_orders);
            }
            st_[idx].in_pos = true;
        }
    } else {
        if(ctx_.persistence_count(idx)==0 || ctx_.imbalance(idx)<ctx_.IMBALANCE_THRESHOLD){
            st_[idx].in_pos = false;
        }
    }
}

}  // namespace trading::strategy