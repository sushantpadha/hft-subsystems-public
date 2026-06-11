#include "OrderBookImbalance.hpp"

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
    
    if(!st_[idx].in_pos && ctx_.persistence_count(idx)>=PERSISTENCE_THRESHOLD){
        
    }
}

}  // namespace trading::strategy