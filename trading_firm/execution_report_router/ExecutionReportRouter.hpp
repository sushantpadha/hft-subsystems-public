#pragma once

#include "hft/interfaces/execution_listener.hpp"
#include "hft/fixed_vector.hpp"

namespace limits {
    const int kMaxExecutionListeners = 8;
}

namespace trading::exec_listener {

    class ExecutionReportRouter : public hft::IExecutionListener {
    public:
        bool add_listener(hft::IExecutionListener& listener);

        void on_order_accepted(
            const hft::protocol::ouch42::OrderAcceptedMessage& msg
        ) override;

        void on_order_executed(
            const hft::protocol::ouch42::OrderExecutedMessage& msg
        ) override;

        void on_order_cancelled(
            const hft::protocol::ouch42::OrderCancelledMessage& msg
        ) override;

    private:
        hft::FixedVector<
            std::reference_wrapper<hft::IExecutionListener>,
            limits::kMaxExecutionListeners
        > listeners_;
    };
}