#include "SmartOrderRouter.hpp"

namespace trading::sor {

void SmartOrderRouter::route_order(
    const hft::ParentOrder& parent,
    hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8>& out_child_orders
) {
    // TODO(group3): Implement smart order routing (see README §1, subsystem 3).
    //
    // Required behaviour:
    //   1. SLICE the parent order into one or more child orders.
    //   2. CHOOSE a venue for each child from `venues_` (one IVenueClient per
    //      venue; venues are registered via add_venue()).
    //   3. CHOOSE passive vs. aggressive placement per child.
    //   4. Build an OUCH EnterOrderMessage 'O' for each child (big-endian:
    //      swap32 shares/price), give each a unique user_order_token using
    //      next_token_id_, and push it into out_child_orders.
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

}  // namespace trading::sor
