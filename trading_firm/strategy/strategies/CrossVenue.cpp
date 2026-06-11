#include "CrossVenue.hpp"

namespace trading::strategy {

void CrossVenueStrategy::on_update(const hft::BookUpdate& u) {
    const auto vid=u.venue_id;
    if (vid >= MAX_VENUES) return;
    const auto* vs=ctx_.states[vid];
    if (!vs) return;
    const auto sid=vs->lookup_symbol(u.symbol);
    if (sid == INVALID_SYMBOL_ID) return;

    const uint32_t idx = hft::book_index(static_cast<uint8_t>(vid), static_cast<uint16_t>(sid));
}

}  // namespace trading::strategy

namespace trading::strategy {

StrategyEngine::StrategyEngine(hft::ISmartOrderRouter& sor) : sor_(sor) {}

void StrategyEngine::update_venue_state(const hft::BboUpdate& bbo) {
    std::string sym(bbo.symbol.value.data(), 8);
    auto& venues = market_venue_states_[sym];
    venues[bbo.venue_id] = {bbo.bid_price, bbo.ask_price, true};
}

void StrategyEngine::run_cross_venue_arb(const hft::BboUpdate& bbsymo) {
    // TODO: Improve the speed (by instead of looping just check against best one), other optimizations

    std::string sym(bbo.symbol.value.data(), 8);
    const auto& all_venues = market_venue_states_[sym];
    const auto& current = all_venues[bbo.venue_id];
    if (!current.has_data) return;
    
    // (OPTIMIZATION) in our prototype their are only 8 venues, so loop would be really good (but we can optimize it too)
    for (size_t i = 0; i < MAX_VENUES; ++i) {
        if (i == bbo.venue_id || !all_venues[i].has_data) continue;
        const auto& other = all_venues[i];
        
        // Current Venue Bid > Other Venue Ask
        if (current.bid_price.ticks > other.ask_price.ticks && other.ask_price.ticks > 0) {
            // Buy the cheap Ask
            hft::ParentOrder buy_order{bbo.symbol, hft::Side::Buy, 100, other.ask_price};
            hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8> buy_children;
            sor_.route_order(buy_order, buy_children);
            
            // Sell into the high Bid
            hft::ParentOrder sell_order{bbo.symbol, hft::Side::Sell, 100, current.bid_price};
            hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8> sell_children;
            sor_.route_order(sell_order, sell_children);
            
            std::cout << "[Arb] Executed Buy-Sell pair for " << sym << " profit: " 
                      << (current.bid_price.ticks - other.ask_price.ticks) << " ticks\n";
        }
        
        // Other Venue Bid > Current Venue Ask
        if (other.bid_price.ticks > current.ask_price.ticks && current.ask_price.ticks > 0) {
            // Buy current cheap Ask
            hft::ParentOrder buy_order{bbo.symbol, hft::Side::Buy, 100, current.ask_price};
            hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8> buy_children;
            sor_.route_order(buy_order, buy_children);
            
            // Sell into other high Bid
            hft::ParentOrder sell_order{bbo.symbol, hft::Side::Sell, 100, other.bid_price};
            hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8> sell_children;
            sor_.route_order(sell_order, sell_children);
            std::cout << "[Arb] Executed Buy-Sell pair for " << sym << " profit: " 
                      << (other.bid_price.ticks - current.ask_price.ticks) << " ticks\n";
        }
    }
}

void StrategyEngine::on_book_update(const hft::BookUpdate&) {
    // No-op
}

void StrategyEngine::on_bbo_update(const hft::BboUpdate& bbo) {
    // Strategy 1: Cross-venue arbitrage
    update_venue_state(bbo);
    run_cross_venue_arb(bbo);
}

}  // namespace trading::strategy