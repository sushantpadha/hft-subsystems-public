#include "SmartOrderRouter.hpp"

namespace trading::sor {

void SmartOrderRouter::route_order(
    const hft::ParentOrder& parent,
    hft::FixedVector<hft::ChildOrder, 16>& out_child_orders //! was EnterOrderMessage,8
) {
    // TODO(group3): Implement smart order routing (see README §1, subsystem 3).
    //
    // Required behaviour:
    //   1. SLICE the parent order into one or more child orders.
    //   2. CHOOSE a venue for each child from `venues_` (one IVenueClient per
    //      venue; venues are registered via add_venue()).
    //   3. CHOOSE passive vs. aggressive placement per child.
    //   4. Build a ChildOrder for each child (symbol, side, price, qty, tif,
    //      venue_id, child_id from next_token_id_++) and push into out_child_orders.
    //   5. Dispatch each child to its venue via venues_[i]->send(child).
    //
    // Track child-order status from execution reports and compute basic metrics
    // (fill rate, slippage vs. arrival price) — see the IExecutionListener path.
    //
    // Stretch (README §6.9): TWAP/VWAP scheduling, queue-position estimation,
    // fee/rebate-aware venue selection, internalization/crossing.

    (void)parent;
    (void)out_child_orders;
    (void)venues_;
    (void)next_token_id_;
}

void SmartOrderRouter::on_order_accepted(
    const hft::protocol::ouch42::OrderAcceptedMessage& msg
) {(void)msg;}

void SmartOrderRouter::on_order_executed(
    const hft::protocol::ouch42::OrderExecutedMessage& msg
) {(void)msg;}

void SmartOrderRouter::on_order_cancelled(
    const hft::protocol::ouch42::OrderCancelledMessage& msg
) {(void)msg;}

void SmartOrderRouter::on_order_rejected(
    const hft::protocol::ouch42::OrderRejectedMessage& msg
) {(void)msg;}


}  // namespace trading::sor
