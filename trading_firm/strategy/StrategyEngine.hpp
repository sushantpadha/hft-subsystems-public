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

    void on_order_accepted(
        const hft::protocol::ouch42::OrderAcceptedMessage& msg
    ) override;

    void on_order_executed(
        const hft::protocol::ouch42::OrderExecutedMessage& msg
    ) override;

    void on_order_cancelled(
        const hft::protocol::ouch42::OrderCancelledMessage& msg
    ) override;

    void on_order_rejected(
        const hft::protocol::ouch42::OrderRejectedMessage& msg
    ) override;
};

}  // namespace trading::strategy
