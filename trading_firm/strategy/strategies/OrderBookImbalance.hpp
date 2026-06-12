#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/interfaces/execution_listener.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"
#include "../SEContext.hpp"
#include <array>
#include <cstdint>

namespace trading::strategy {

class OrderBookImbalance : public hft::IStrategy, public hft::IExecutionListener {
private:
    const SEContext& ctx_;
    hft::ISmartOrderRouter* router_{nullptr};
    bool has_pending_{false};
    static constexpr auto    DELTA                = 100;
    static constexpr auto    PERSISTENCE_THRESHOLD = 3;
    static constexpr auto    FLOW_MIN             = 10;
    static constexpr int64_t MAX_LONG             = 20;
public:
    OrderBookImbalance(const SEContext& ctx) : ctx_(ctx) {}
    void set_router(hft::ISmartOrderRouter* r) override { router_ = r; }
    void on_update(const hft::BookUpdate& u) override;

    void on_order_accepted (const hft::protocol::ouch42::OrderAcceptedMessage&)  override {}
    void on_order_executed (const hft::protocol::ouch42::OrderExecutedMessage&)  override { has_pending_ = false; }
    void on_order_cancelled(const hft::protocol::ouch42::OrderCancelledMessage&) override { has_pending_ = false; }
    void on_order_rejected (const hft::protocol::ouch42::OrderRejectedMessage&)  override { has_pending_ = false; }
};

}  // namespace trading::strategy
