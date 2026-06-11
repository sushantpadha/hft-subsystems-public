#include "ExecutionReportRouter.hpp"

namespace trading::exec_listener {

    void ExecutionReportRouter::add_listener(hft::IExecutionListener& listener) {
        listeners_.push_back(std::ref(listener));
    }

    void ExecutionReportRouter::on_order_accepted(
        const hft::protocol::ouch42::OrderAcceptedMessage& msg
    ) {
        for(auto listener : listeners_) {
            listener.get().on_order_accepted(msg);
        } 
    }

    void ExecutionReportRouter::on_order_executed(
        const hft::protocol::ouch42::OrderExecutedMessage& msg
    ) {
        for(auto listener : listeners_) {
            listener.get().on_order_executed(msg);
        }
    }

    void ExecutionReportRouter::on_order_cancelled(
        const hft::protocol::ouch42::OrderCancelledMessage& msg
    ) {
        for(auto listener : listeners_) {
            listener.get().on_order_cancelled(msg);
        }
    }

    void ExecutionReportRouter::on_order_rejected(
        const hft::protocol::ouch42::OrderRejectedMessage& msg
    ) {
        for(auto listener : listeners_) {
            listener.get().on_order_rejected(msg);
        }
    }
}
