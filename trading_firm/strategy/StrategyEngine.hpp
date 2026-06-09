#pragma once

#include "hft/interfaces/market_data_sink.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/strategy.hpp"
#include "hft/fixed_vector.hpp"

namespace trading::strategy {

class StrategyEngine : public hft::IMarketDataSink {
private:
    hft::ISmartOrderRouter& sor_;
    hft::FixedVector<hft::IStrategy*, 8> strategies_;

public:
    StrategyEngine(hft::ISmartOrderRouter& sor);
    virtual ~StrategyEngine() = default;

    void add_strategy(hft::IStrategy* strategy);

    void on_book_update(const hft::BookUpdate& update) override;
};

}  // namespace trading::strategy
