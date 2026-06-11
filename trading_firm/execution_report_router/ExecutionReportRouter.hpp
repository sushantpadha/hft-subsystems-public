#pragma once

#include "hft/interfaces/execution_listener.hpp"
#include <functional>
#include <vector>


namespace limits {
    const int kMaxExecutionListeners = 8;
}

namespace trading::exec_listener {

    class ExecutionReportRouter : public hft::IExecutionListener {
    public:
        void add_listener(hft::IExecutionListener& listener);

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

    private:
        std::vector<
            std::reference_wrapper<hft::IExecutionListener>
        > listeners_;
    };
}
