#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/interfaces/execution_listener.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "../SEContext.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace trading::strategy {

class MeanReversionStrategy : public hft::IStrategy, public hft::IExecutionListener {
public:
    // ! all thresholds in double-tick units (mid = bid+ask)
    static constexpr hft::Price    TICKS_THRESHOLD  = 16;
    static constexpr hft::Price    STDDEV_MULT      = 2;
    static constexpr hft::Price    FLOW_MIN         = 100;
    static constexpr hft::Quantity BASE_QTY         = 5;
    static constexpr hft::Quantity MAX_QTY          = 50;
    static constexpr hft::Price    FLOW_SCALE       = 500;
    static constexpr int64_t       MAX_LONG         = 20;
    static constexpr int64_t       MAX_SHORT        = -20;
private:

    const SEContext         &ctx_;
    hft::ISmartOrderRouter  *router_{nullptr};
    std::array<bool, MAX_BOOKS> in_position_{};
    int32_t                  pending_idx_{-1};

    // return true if flow mathces price displacement and is atleast FLOW_MIN
    static bool flowWithMove(hft::Price diff, hft::Price flow) noexcept {
        if (std::abs(flow) < FLOW_MIN) return false;
        return ((diff * flow) > 0);
    }

    // based on flow
    inline hft::Quantity sizedQty(hft::Price /*diff*/, hft::Price flow) const noexcept {
        const hft::Quantity sized = static_cast<hft::Quantity>(
            (flow < 0 ? -flow : flow) / FLOW_SCALE);
        return std::clamp(sized, BASE_QTY, MAX_QTY);
    }

public:
    explicit MeanReversionStrategy(const SEContext &ctx) : ctx_(ctx) {}

    void set_router(hft::ISmartOrderRouter *router) override { router_ = router; }
    void on_update(const hft::BookUpdate &update) override;

    void on_order_accepted(const hft::protocol::ouch42::OrderAcceptedMessage&) override {}
    void on_order_executed(const hft::protocol::ouch42::OrderExecutedMessage&) override  { clear_pending(); }
    void on_order_cancelled(const hft::protocol::ouch42::OrderCancelledMessage&) override { clear_pending(); }
    void on_order_rejected(const hft::protocol::ouch42::OrderRejectedMessage&) override  { clear_pending(); }

private:
    void clear_pending() {
        if (pending_idx_ >= 0) {
            in_position_[pending_idx_] = false;
            pending_idx_ = -1;
        }
    }
};

} // namespace trading::strategy
