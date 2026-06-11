#include "StrategyEngine.hpp"
#include <iostream>

namespace trading::strategy {

StrategyEngine::StrategyEngine(hft::ISmartOrderRouter& sor) : sor_(sor) {}

void StrategyEngine::on_book_update(const hft::BookUpdate& update) {
    //! stub: buy 100 when ask has liquidity; merged from removed on_bbo_update
    if (update.ask_size > 0) { //! was bbo.ask_size.shares (Quantity now uint32_t)
        hft::ParentOrder parent{};
        parent.symbol      = update.symbol;
        parent.side        = hft::Side::Buy;
        parent.qty         = 100;
        parent.limit_price = update.ask_price;

        hft::FixedVector<hft::ChildOrder, 16> child_orders; //! was FixedVector<EnterOrderMessage,8> — wrong type
        sor_.route_order(parent, child_orders);
    }
}

void StrategyEngine::on_order_accepted(
    const hft::protocol::ouch42::OrderAcceptedMessage& msg
) {(void)msg;}

void StrategyEngine::on_order_executed(
    const hft::protocol::ouch42::OrderExecutedMessage& msg
) {(void)msg;}

void StrategyEngine::on_order_cancelled(
    const hft::protocol::ouch42::OrderCancelledMessage& msg
) {(void)msg;}

void StrategyEngine::on_order_rejected(
    const hft::protocol::ouch42::OrderRejectedMessage& msg
) {(void)msg;}

}  // namespace trading::strategy
