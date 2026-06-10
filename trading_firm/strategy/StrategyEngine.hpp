#pragma once

#include "hft/interfaces/market_data_sink.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/execution_listener.hpp"

namespace trading::strategy {

class StrategyEngine : public hft::IMarketDataSink, public hft::IExecutionListener {
private:
    hft::ISmartOrderRouter& sor_;

public:
    StrategyEngine(hft::ISmartOrderRouter& sor);
    virtual ~StrategyEngine() = default;

    void on_book_update(const hft::BookUpdate& book) override;
    void on_bbo_update(const hft::BboUpdate& bbo) override;
};

}  // namespace trading::strategy
