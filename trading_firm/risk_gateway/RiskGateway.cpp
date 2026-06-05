#include "RiskGateway.hpp"

namespace trading::risk {

RiskGateway::RiskGateway(uint32_t max_shares, int64_t collar_bps, uint64_t max_msgs_per_ms)
    : max_shares_(max_shares), collar_bps_(collar_bps), max_msgs_per_ms_(max_msgs_per_ms) {}

bool RiskGateway::validate_order(
    const hft::protocol::ouch42::EnterOrderMessage& order,
    char* out_reject_reason
) {
    // TODO(group4): Implement the outbound pre-trade risk checks — the last gate
    // before an order hits the wire (see README §1, subsystem 4).
    //
    // Reject (return false and write a short reason into out_reject_reason) when:
    //   1. Order size exceeds max_shares_                      -> e.g. "ERR_SIZE"
    //   2. Price is outside the collar around reference_price_
    //      (collar_bps_ basis points)                         -> e.g. "ERR_PRICE"
    //   3. Message rate exceeds max_msgs_per_ms_ in the
    //      current 1ms window                                 -> e.g. "ERR_RATE"
    // Otherwise return true.
    //
    // Remember the OUCH wire is big-endian — swap32 order.shares / order.price
    // before comparing. reference_price_ is fed via set_reference_price().
    //
    // Stretch (README §6.9): position & notional limits, global kill-switch,
    // duplicate-order detection, self-trade prevention.

    (void)order;
    (void)max_shares_;
    (void)collar_bps_;
    (void)max_msgs_per_ms_;
    (void)last_window_ns_;
    (void)count_;
    (void)reference_price_;

    out_reject_reason[0] = '\0';
    return true;  // accept-all placeholder — implement the checks above
}

}  // namespace trading::risk
