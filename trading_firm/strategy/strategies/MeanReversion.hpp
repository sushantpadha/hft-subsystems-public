#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "../SEContext.hpp"

#include <algorithm>
#include <cstdlib>

namespace trading::strategy {

class MeanReversionStrategy : public hft::IStrategy {
public:
    // ! all thresholds in double-tick units (mid = bid+ask)
    static constexpr hft::Price    TICKS_THRESHOLD  = 16;
    static constexpr hft::Price    STDDEV_MULT      = 2;
    static constexpr hft::Price    FLOW_MIN         = 100;
    static constexpr hft::Quantity BASE_QTY         = 5;
    static constexpr hft::Quantity MAX_QTY          = 50;
    static constexpr hft::Price    FLOW_SCALE       = 500;
private:

    const SEContext         &ctx_;
    hft::ISmartOrderRouter  *router_{nullptr};
    bool                     in_position_{false};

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
};

} // namespace trading::strategy
