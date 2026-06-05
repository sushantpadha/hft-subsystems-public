#include "StrategyEngine.hpp"
#include <iostream>

namespace trading::strategy {

StrategyEngine::StrategyEngine(hft::ISmartOrderRouter& sor) : sor_(sor) {}

void StrategyEngine::on_book_update(const hft::BookUpdate&) {
    // No-op
}

void StrategyEngine::on_bbo_update(const hft::BboUpdate& bbo) {
    // Simple mock logic: buy 100 shares when ask liquidity is present
    if (bbo.ask_size.shares > 0) {
        hft::ParentOrder parent{};
        parent.symbol = bbo.symbol;
        parent.side = hft::Side::Buy;
        parent.qty = 100;
        parent.limit_price = bbo.ask_price;

        hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8> child_orders;
        sor_.route_order(parent, child_orders);
    }
}

}  // namespace trading::strategy
