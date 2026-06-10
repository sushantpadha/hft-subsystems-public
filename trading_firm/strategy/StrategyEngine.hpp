#pragma once

#include "hft/interfaces/market_data_sink.hpp"
#include "hft/interfaces/smart_order_router.hpp"

namespace trading::strategy {

class StrategyEngine : public hft::IMarketDataSink {
private:
    hft::ISmartOrderRouter& sor_;

public:
    StrategyEngine(hft::ISmartOrderRouter& sor);
    virtual ~StrategyEngine() = default;

    void on_book_update(const hft::BookUpdate& update) override; //! removed stale on_bbo_update (BboUpdate gone)
};

}  // namespace trading::strategy
