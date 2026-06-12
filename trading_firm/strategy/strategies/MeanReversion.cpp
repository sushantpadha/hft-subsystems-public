#include "MeanReversion.hpp"
#include "hft/values.hpp"
#include <iostream>

namespace trading::strategy {

void MeanReversionStrategy::on_update(const hft::BookUpdate &update) {
    if (!router_ || update.has_gap) return;
    const auto vid = update.venue_id;
    if (vid >= hft::MAX_VENUES) return;

    const hft::SymbolId sid = ctx_.lookup_symbol(update);
    if (sid == hft::INVALID_SYMBOL_ID) return;

    const uint32_t idx = hft::book_index(static_cast<uint8_t>(vid), static_cast<uint16_t>(sid));

    if (!ctx_.isActive(vid) || !ctx_.roll_slow[idx].full()) return;

    const hft::Price m    = ctx_.mid(idx);
    const hft::Price mean = ctx_.slow_ma(idx);
    const hft::Price flow = ctx_.signed_flow(idx);

    const hft::Price threshold = std::max(hft::Price(TICKS_THRESHOLD),
                                          hft::Price(STDDEV_MULT * ctx_.baseline_stddev[idx]));

    const hft::Price diff = m - mean;
    if (std::abs(diff) < threshold) return;

    if (ctx_.flow_buf[idx].full() && flowWithMove(diff, flow)) return;

    if (in_position_[idx]) return;

    auto pit = ctx_.net_position_.find(update.symbol);
    const int64_t pos = (pit == ctx_.net_position_.end()) ? 0 : pit->second;

    hft::ParentOrder parent{};
    parent.symbol   = update.symbol;
    parent.qty      = sizedQty(diff, flow);
    parent.tif      = hft::TimeInForce::Ioc;
    parent.venue_id = vid;

    if (diff > 0) {
        if (pos <= MAX_SHORT) return;
        parent.side        = hft::Side::Sell;
        parent.limit_price = update.bid_price;
    } else {
        if (pos >= MAX_LONG) return;
        parent.side        = hft::Side::Buy;
        parent.limit_price = update.ask_price;
    }

    hft::FixedVector<hft::ChildOrder, 16> children;
    router_->route_order(parent, children);
    if (!children.empty()) {
        in_position_[idx] = true;
        pending_idx_ = static_cast<int32_t>(idx);
        std::cerr << "[MR] " << (parent.side == hft::Side::Sell ? "SELL" : "BUY")
                  << " " << std::string(parent.symbol.data(), 8)
                  << " qty=" << parent.qty << " @" << parent.limit_price << "\n";
    }
}

} // namespace trading::strategy
