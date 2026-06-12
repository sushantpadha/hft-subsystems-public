#include "StrategyEngine.hpp"

namespace trading::strategy {

void StrategyEngine::init_from(std::span<const hft::IVenueState*> venue_states) {
    ctx_.init(venue_states);
}

void StrategyEngine::on_book_update(const hft::BookUpdate& update) {
    ctx_.update(update);
    for (auto* s : strategies_)
        s->on_update(update);
}

// call all the registered listeners
void StrategyEngine::on_order_accepted(const hft::protocol::ouch42::OrderAcceptedMessage& msg) {
    for (auto* l : exec_listeners_) l->on_order_accepted(msg);
}
void StrategyEngine::on_order_executed(const hft::protocol::ouch42::OrderExecutedMessage& msg) {
    for (auto* l : exec_listeners_) l->on_order_executed(msg);
}
void StrategyEngine::on_order_cancelled(const hft::protocol::ouch42::OrderCancelledMessage& msg) {
    for (auto* l : exec_listeners_) l->on_order_cancelled(msg);
}
void StrategyEngine::on_order_rejected(const hft::protocol::ouch42::OrderRejectedMessage& msg) {
    for (auto* l : exec_listeners_) l->on_order_rejected(msg);
}


}  // namespace trading::strategy
