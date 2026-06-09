#include "RiskGateway.hpp"

namespace trading::risk {

RiskGateway::RiskGateway(uint32_t max_shares, int64_t collar_bps, uint64_t max_msgs_per_ms)
    : max_shares_(max_shares), collar_bps_(collar_bps), max_msgs_per_ms_(max_msgs_per_ms) {}

void write_reason(char* out_reject_reason, const std::string& message) {
    // looking at caller, may need to be changed
    // for(size_t i{}; i < message.size(); i++) out_reject_reason[i] = message.at(i);
    // out_reject_reason[message.size()] = '\0';

    *out_reject_reason = message[4];
}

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

    if(hft::common::swap32(order.shares) > max_shares_) {
        write_reason(out_reject_reason, "ERR_SIZE");
        return false;
    }


    int32_t order_price = hft::common::swap32(order.price);
    int64_t reference_price = reference_price_.ticks;
    int64_t band = reference_price * collar_bps_ / 10000;

    if(reference_price != 0 &&
        (order_price < reference_price - band 
            || order_price > reference_price + band)) {
        write_reason(out_reject_reason, "ERR_PRICE");
        return false;
    }

    int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    
    if(now_ns - last_window_ns_ > 1'000'000) {
        last_window_ns_ = now_ns;
        count_ = 1;
    } else if(++count_ > max_msgs_per_ms_) {
        write_reason(out_reject_reason, "ERR_RATE");
        return false;
    }

    return true;
}

}  // namespace trading::risk
