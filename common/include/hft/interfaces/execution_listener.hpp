#pragma once

#include "hft/ouch_42.hpp"

namespace hft {

class IExecutionListener {
public:
    virtual ~IExecutionListener() = default;

    virtual void on_order_accepted(
        const hft::protocol::ouch42::OrderAcceptedMessage& msg
    ) = 0;

    virtual void on_order_executed(
        const hft::protocol::ouch42::OrderExecutedMessage& msg
    ) = 0;

    virtual void on_order_cancelled(
        const hft::protocol::ouch42::OrderCancelledMessage& msg
    ) = 0;

    virtual void on_order_rejected(
        const hft::protocol::ouch42::OrderRejectedMessage& msg) = 0;

};

}