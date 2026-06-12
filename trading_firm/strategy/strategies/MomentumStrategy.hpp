#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/interfaces/execution_listener.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"
#include "../SEContext.hpp"
#include <array>
#include <cstdint>

namespace trading::strategy {

class MomentumStrategy : public hft::IStrategy, public hft::IExecutionListener {
private:
    const SEContext& ctx_;
    hft::ISmartOrderRouter* router_{nullptr};
    struct MomState { int8_t prev_sign{0}; bool in_pos{false}; };
    std::array<MomState, MAX_BOOKS> st_;
    int32_t pending_idx_{-1};
    static constexpr auto FLOW_MIN = 50;
    static constexpr auto DELTA = 100;
public:
    MomentumStrategy(const SEContext& ctx) : ctx_(ctx) {}
    void set_router(hft::ISmartOrderRouter* r) override { router_ = r; }
    void on_update(const hft::BookUpdate& u) override;

    void on_order_accepted(const hft::protocol::ouch42::OrderAcceptedMessage&) override {}
    void on_order_executed(const hft::protocol::ouch42::OrderExecutedMessage&) override  { clear_pending(); }
    void on_order_cancelled(const hft::protocol::ouch42::OrderCancelledMessage&) override { clear_pending(); }
    void on_order_rejected(const hft::protocol::ouch42::OrderRejectedMessage&) override  { clear_pending(); }

private:
    void clear_pending() {
        if (pending_idx_ >= 0) {
            st_[pending_idx_].in_pos = false;
            pending_idx_ = -1;
        }
    }
};

}  // namespace trading::strategy
