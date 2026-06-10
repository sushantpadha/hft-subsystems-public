#pragma once

#include "hft/interfaces/market_data_sink.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/strategy.hpp"
#include "SEContext.hpp"
#include <span>
#include "hft/fixed_vector.hpp"

namespace trading::strategy {

class StrategyEngine : public hft::IMarketDataSink {
private:
    hft::ISmartOrderRouter& sor_;
    hft::FixedVector<hft::IStrategy*, 8> strategies_;
    SEContext ctx_;

public:
    explicit StrategyEngine(hft::ISmartOrderRouter& sor) : sor_(sor) {}
    // injects VenueState
    void init_from(std::span<const hft::IVenueState*> venue_states);
    // injects strategies; router handed over per IStrategy contract
    void add_strategy(hft::IStrategy* s) {
        s->set_router(&sor_);
        strategies_.push_back(s);
    }

    const SEContext& ctx() const { return ctx_; }

    virtual ~StrategyEngine() = default;

    void on_book_update(const hft::BookUpdate& update) override;
};

}  // namespace trading::strategy
