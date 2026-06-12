#include "ExecutionReportRouter.hpp"

#include <iostream>
#include <string_view>

#include "hft/endian.hpp"

namespace trading::exec_listener {

    namespace {
        std::string_view token_view(const char token[14]) {
            return {token, 14};
        }
    }

    void ExecutionReportRouter::add_listener(hft::IExecutionListener& listener) {
        listeners_.push_back(&listener);
    }

    void ExecutionReportRouter::on_order_accepted(
        const hft::protocol::ouch42::OrderAcceptedMessage& msg
    ) {
        std::cout << "[exec_listener] accepted token="
                  << token_view(msg.user_order_token)
                  << " side=" << msg.buy_sell_indicator
                  << " qty=" << hft::common::swap32(msg.shares)
                  << " price=" << hft::common::swap32(msg.price) / 10000.0
                  << " ref=" << hft::common::swap64(msg.order_reference_number)
                  << "\n";
        for (auto* l : listeners_) l->on_order_accepted(msg);
    }

    void ExecutionReportRouter::on_order_executed(
        const hft::protocol::ouch42::OrderExecutedMessage& msg
    ) {
        std::cout << "[exec_listener] executed token="
                  << token_view(msg.user_order_token)
                  << " qty=" << hft::common::swap32(msg.executed_shares)
                  << " price=" << hft::common::swap32(msg.executed_price) / 10000.0
                  << " match=" << hft::common::swap64(msg.match_number)
                  << "\n";
        for (auto* l : listeners_) l->on_order_executed(msg);
    }

    void ExecutionReportRouter::on_order_cancelled(
        const hft::protocol::ouch42::OrderCancelledMessage& msg
    ) {
        std::cout << "[exec_listener] cancelled token="
                  << token_view(msg.user_order_token)
                  << " qty=" << hft::common::swap32(msg.canceled_shares)
                  << " reason=" << msg.cancel_reason
                  << "\n";
        for (auto* l : listeners_) l->on_order_cancelled(msg);
    }

    void ExecutionReportRouter::on_order_rejected(
        const hft::protocol::ouch42::OrderRejectedMessage& msg
    ) {
        std::cout << "[exec_listener] rejected token="
                  << token_view(msg.user_order_token)
                  << " reason=" << msg.reject_reason
                  << "\n";
        for (auto* l : listeners_) l->on_order_rejected(msg);
    }
}
