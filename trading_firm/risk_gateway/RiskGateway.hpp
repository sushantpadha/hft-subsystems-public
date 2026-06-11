#pragma once

#include "hft/interfaces/risk_gateway.hpp"
#include "hft/types.hpp"
#include "hft/endian.hpp"
#include <chrono>
#include <string>


namespace trading::risk {

class RiskGateway : public hft::IRiskGateway {
private:
    uint32_t max_shares_;
    int64_t collar_bps_;
    uint64_t max_msgs_per_ms_;
    uint64_t last_window_ns_{0};
    uint64_t count_{0};
    hft::Price reference_price_{}; // Latest BBO reference price

public:
    RiskGateway(uint32_t max_shares, int64_t collar_bps, uint64_t max_msgs_per_ms);
    virtual ~RiskGateway() = default;

    void set_reference_price(hft::Price p) {
        reference_price_ = p;
    }

    bool validate_order(
        const hft::protocol::ouch42::EnterOrderMessage& order,
        char* out_reject_reason
    ) override;
};

}  // namespace trading::risk
