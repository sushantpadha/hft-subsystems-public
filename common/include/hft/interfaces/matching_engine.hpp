#pragma once

#include "hft/ouch_42.hpp"

namespace hft {

class IMatchingEngine {
public:
    virtual ~IMatchingEngine() = default;
    
    virtual void process_order(
        const protocol::ouch42::EnterOrderMessage& order,
        protocol::ouch42::OrderAcceptedMessage& out_accept,
        protocol::ouch42::OrderExecutedMessage& out_exec
    ) = 0;
};

}  // namespace hft
