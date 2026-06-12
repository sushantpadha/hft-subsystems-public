#pragma once
#include "hft/exchange_queue.hpp"
#include "hft/interfaces/matching_engine.hpp"
#include "hft/endian.hpp"
#include "hft/timestamp.hpp"
#include "hft/protocol/itch_codec.hpp"   // itch50::to_char(Side)
#include <algorithm>

namespace exchange::publisher{

// MatchResult (host-order) -> ITCH events (big-endian), appended to `out` in FEED order.
// Rule A: one OrderExecuted per trade — the Maker leg only (dedup; OUCH still emits both legs).
// Rule B: AddOrder only for the resting remainder, with the rested qty.
// Rule C: executions BEFORE the add.
// Rule D: cancel -> OrderCancel; reject -> nothing.
template<typename OutVec>
void translate_itch(const MatchResult& r, hft::SeqNo seq, OutVec& out) {
    namespace itch = hft::protocol::itch50;
    using hft::common::swap16; using hft::common::swap32; using hft::common::swap64;
    using hft::common::store_48_bit_ts;

    // --- Rule A: one execution per trade (maker leg); tally taker fills for Rule B ---
    hft::Quantity taker_filled = 0;
    for (const auto& f : r.executions) {
        if (f.role == hft::LiquidityRole::Taker) taker_filled += f.shares;
        if (f.role != hft::LiquidityRole::Maker) continue;             // emit on Maker only

        if (f.at_display_price) {
            itch::OrderExecutedMessage e{};
            e.stock_locate           = swap16(f.stock_locate);
            e.order_reference_number = swap64(f.order_reference_number);  // the resting order
            e.executed_shares        = swap32(f.shares);
            e.match_number           = swap64(f.match_id);
            store_48_bit_ts(e.timestamp, hft::ns_since_midnight(f.timestamp));
            out.push_back({seq, e});
        } else {
            itch::OrderExecutedWithPriceMessage e{};
            e.stock_locate           = swap16(f.stock_locate);
            e.order_reference_number = swap64(f.order_reference_number);
            e.executed_shares        = swap32(f.shares);
            e.match_number           = swap64(f.match_id);
            e.printable              = 'Y';
            e.execution_price        = swap32(static_cast<uint32_t>(f.price));
            store_48_bit_ts(e.timestamp, hft::ns_since_midnight(f.timestamp));
            out.push_back({seq, e});
        }
    }

    // --- Rule B: AddOrder for the rested remainder (only if it actually rested) ---
    if (r.accepted) {
        const Accept& a = *r.accepted;
        hft::Quantity rested = (a.order_quantity > taker_filled)
                                   ? (a.order_quantity - taker_filled) : 0;
        if (rested > 0) {
            itch::AddOrderMessage add{};
            add.stock_locate           = swap16(a.stock_locate);
            add.order_reference_number = swap64(a.order_reference_number);
            add.buy_sell_indicator     = itch::to_char(a.buy_sell_indicator);
            add.shares                 = swap32(rested);                 // rested qty, not original
            std::copy(a.symbol.begin(), a.symbol.end(), add.stock);
            add.price                  = swap32(static_cast<uint32_t>(a.price));
            store_48_bit_ts(add.timestamp, hft::ns_since_midnight(a.timestamp));
            out.push_back({seq, add});
        }
    }

    // --- Rule D: cancel -> OrderCancel ---
    if (r.cancelled) {
        const Cancel& c = *r.cancelled;
        itch::OrderCancelMessage x{};
        x.stock_locate           = swap16(c.stock_locate);
        x.order_reference_number = swap64(c.order_reference_number);
        x.canceled_shares        = swap32(c.canceled_shares);
        store_48_bit_ts(x.timestamp, hft::ns_since_midnight(c.timestamp));
        out.push_back({seq, x});
    }
    // reject -> nothing on the public feed.
}

} //namespace exchange::publisher
