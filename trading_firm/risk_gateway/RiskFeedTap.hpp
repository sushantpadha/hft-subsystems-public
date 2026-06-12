#pragma once

// Forwards every BookUpdate downstream and feeds the mid into that venue's
// RiskGateway (risks_ indexed by VenueId) for its collar check.

#include "hft/event.hpp"
#include "hft/interfaces/market_data_sink.hpp"
#include "RiskGateway.hpp"

#include <span>

namespace trading::risk {

struct RiskFeedTap : hft::IMarketDataSink {
    hft::IMarketDataSink&         downstream_;  // the StrategyEngine
    std::span<RiskGateway* const> risks_;       // indexed by VenueId

    RiskFeedTap(hft::IMarketDataSink& downstream, std::span<RiskGateway* const> risks)
        : downstream_(downstream), risks_(risks) {}

    void on_book_update(const hft::BookUpdate& u) override {
        const hft::Price mid = (u.bid_price + u.ask_price) / 2;
        if (mid > 0 && !u.has_gap &&  // skip stale book
            u.venue_id < risks_.size() && risks_[u.venue_id])
            risks_[u.venue_id]->set_reference_price(mid);
        downstream_.on_book_update(u);
    }
};

}  // namespace trading::risk
