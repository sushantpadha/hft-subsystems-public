#pragma once

#include <optional>

#include "hft/ouch_42.hpp"
#include "hft/fixed_vector.hpp"

struct MatchResult {
    std::optional<hft::protocol::ouch42::OrderAcceptedMessage> accepted{};
    std::optional<hft::protocol::ouch42::OrderCancelledMessage> cancelled{};
    std::optional<hft::protocol::ouch42::OrderRejectedMessage> rejected{};
    hft::FixedVector<hft::protocol::ouch42::OrderExecutedMessage,64> executions{};

    void clear() noexcept {
        accepted.reset();
        cancelled.reset();
        executions.clear();
    }
};

namespace hft {

class IMatchingEngine {
public:
    virtual ~IMatchingEngine() = default;
    
    virtual void process_order(
        const protocol::ouch42::EnterOrderMessage& order,
        MatchResult& out_result
    ) = 0;

    virtual void process_cancel_order(
        const protocol::ouch42::CancelOrderMessage& order,
        MatchResult& out_result
    ) = 0;

    virtual void process_replace_order(
        const protocol::ouch42::ReplaceOrderMessage& order,
        MatchResult& out_result
    ) = 0;
};

}  // namespace hft
