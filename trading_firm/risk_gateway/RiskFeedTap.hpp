#pragma once

#include "hft/event.hpp"
#include "hft/interfaces/market_data_sink.hpp"
#include "RiskGateway.hpp"

namespace trading::risk {

struct RiskFeedTap : hft::IMarketDataSink {
    hft::IMarketDataSink& downstream_;  // the StrategyEngine
    RiskGateway&          risk_;

    RiskFeedTap(hft::IMarketDataSink& downstream, RiskGateway& risk)
        : downstream_(downstream), risk_(risk) {}

    void on_book_update(const hft::BookUpdate& u) override {
        const hft::Price mid = (u.bid_price + u.ask_price) / 2;
        if (mid > 0 && !u.has_gap)          // don't trust a stale book
            risk_.set_reference_price(mid);
        downstream_.on_book_update(u);      // downstream sees every update
    }
};

}  // namespace trading::risk
