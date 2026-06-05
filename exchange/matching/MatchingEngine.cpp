#include "MatchingEngine.hpp"

namespace exchange::matching {

void MatchingEngine::process_order(
    const hft::protocol::ouch42::EnterOrderMessage& order,
    hft::protocol::ouch42::OrderAcceptedMessage& out_accept,
    hft::protocol::ouch42::OrderExecutedMessage& out_exec
) {
    // TODO(group2): Implement the price-time-priority matching engine.
    //
    // Required behaviour (see README §1, subsystem 6):
    //   1. Populate `out_accept` (an OUCH OrderAccepted 'A'): copy token/stock/
    //      side/shares/price across, assign a unique order_reference_number
    //      (use next_order_ref_), and set order_state. Remember the OUCH wire is
    //      big-endian — use hft::common::swap32/swap64 when reading/writing.
    //   2. Walk the resting book on the opposite side (`bids_` / `asks_`) and
    //      match while the incoming order crosses, honouring PRICE then TIME
    //      priority. Decrement filled quantity; remove fully-filled resting
    //      orders.
    //   3. Rest any unfilled remainder on this order's own side of the book.
    //   4. If anything matched, populate `out_exec` (OUCH OrderExecuted 'E')
    //      with executed_shares / executed_price and a unique match_number
    //      (use next_match_id_). If nothing matched, set
    //      `out_exec.message_type = 0` so the gateway knows not to send it.
    //
    // Stretch (README §6.9): IOC/FOK/post-only/market orders, iceberg/hidden,
    // self-trade prevention, pro-rata matching.

    (void)order;
    (void)out_accept;
    (void)bids_;
    (void)asks_;
    (void)next_order_ref_;
    (void)next_match_id_;

    out_exec.message_type = 0;  // no execution yet — replace once matching works
}

}  // namespace exchange::matching
