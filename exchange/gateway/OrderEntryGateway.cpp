#include "OrderEntryGateway.hpp"

#include <iostream>
#include <thread>
#include <algorithm>
#include <array>
#include <string_view>

#include "hft/net/tcp.hpp"
#include "hft/protocol/ouch_codec.hpp"
#include "hft/endian.hpp"

namespace exchange::gateway {

namespace {
std::string_view token_view(const char token[14]) {
    return {token, 14};
}

std::string_view token_view(const hft::OrderToken& token) {
    return {token.data(), token.size()};
}
}

OrderEntryGateway::OrderEntryGateway(std::string name, int port, hft::IMatchingEngine& engine)
    : name_(std::move(name)), port_(port), engine_(engine) {}

void OrderEntryGateway::run() {
    hft::net::TcpListener listener(port_);
    if (!listener.is_valid()) {
        std::cerr << "[order_gateway] failed to listen on TCP :" << port_ << "\n";
        exit(EXIT_FAILURE);
    }

    std::cout << "[order_gateway] listening on TCP :" << port_ << "\n";

    while (true) {
        hft::SocketHandle conn = listener.accept();
        if (!conn.is_valid()) {
            std::cerr << "[order_gateway] accept failed\n";
            continue;
        }
        std::cout << "[order_gateway] accepted client connection\n";
        std::thread t(&OrderEntryGateway::handle, this, std::move(conn));
        t.detach();
    }
}

bool OrderEntryGateway::send_result(hft::SocketHandle& conn, const MatchResult& out_result) {
    if (out_result.rejected) {
        const Reject& rej = *out_result.rejected;
        hft::protocol::ouch42::OrderRejectedMessage out_rej{};

        out_rej.message_type = 'J';
        out_rej.timestamp = hft::common::swap64(static_cast<uint64_t>(rej.timestamp));
        std::copy(rej.user_order_token.begin(), rej.user_order_token.end(), out_rej.user_order_token);
        out_rej.reject_reason = hft::protocol::ouch42::to_char(rej.reason);

        std::array<std::byte, sizeof(hft::protocol::ouch42::OrderRejectedMessage)> rej_buf{};
        hft::protocol::ouch42::encode_rejected(out_rej, rej_buf);
        std::cout << "[order_gateway] send rejected: token="
                  << token_view(rej.user_order_token)
                  << " reason=" << hft::protocol::ouch42::to_char(rej.reason)
                  << "\n";
        if (!hft::net::write_all(conn.get(), rej_buf)) return false;
    }

    if (out_result.cancelled) {
        const Cancel& can = *out_result.cancelled;
        hft::protocol::ouch42::OrderCancelledMessage out_can{};

        out_can.message_type = 'C';
        out_can.timestamp = hft::common::swap64(static_cast<uint64_t>(can.timestamp));
        std::copy(can.user_order_token.begin(), can.user_order_token.end(), out_can.user_order_token);
        out_can.canceled_shares = hft::common::swap32(can.canceled_shares);
        out_can.cancel_reason = hft::protocol::ouch42::to_char(can.reason);

        std::array<std::byte, sizeof(hft::protocol::ouch42::OrderCancelledMessage)> can_buf{};
        hft::protocol::ouch42::encode_cancelled(out_can, can_buf);
        std::cout << "[order_gateway] send cancelled: token="
                  << token_view(can.user_order_token)
                  << " shares=" << can.canceled_shares
                  << " reason=" << hft::protocol::ouch42::to_char(can.reason)
                  << "\n";
        if (!hft::net::write_all(conn.get(), can_buf)) return false;
    }

    if (out_result.accepted) {
        const Accept& acc = *out_result.accepted;
        hft::protocol::ouch42::OrderAcceptedMessage out_acc{};

        out_acc.message_type = 'A';
        out_acc.timestamp = hft::common::swap64(static_cast<uint64_t>(acc.timestamp));
        std::copy(acc.user_order_token.begin(), acc.user_order_token.end(), out_acc.user_order_token);
        out_acc.buy_sell_indicator = hft::protocol::ouch42::to_char(acc.buy_sell_indicator);
        out_acc.shares = hft::common::swap32(acc.order_quantity);
        std::copy(acc.symbol.begin(), acc.symbol.end(), out_acc.stock);
        out_acc.price = hft::common::swap32(static_cast<uint32_t>(acc.price));
        out_acc.time_in_force = hft::common::swap32((acc.tif == hft::TimeInForce::Ioc) ? 0u : 99999u);
        out_acc.display = acc.is_displayed ? 'Y' : 'N';
        out_acc.order_reference_number = hft::common::swap64(acc.order_reference_number);
        out_acc.capacity = hft::protocol::ouch42::to_char(acc.capacity);
        out_acc.intermarket_sweep = 'N';
        out_acc.minimum_quantity = hft::common::swap32(acc.minimum_quantity);
        out_acc.cross_type = 'N';                              
        out_acc.order_state = 'L';                             
        out_acc.bbo_weight_indicator = ' ';

        std::array<std::byte, sizeof(hft::protocol::ouch42::OrderAcceptedMessage)> acc_buf{};
        hft::protocol::ouch42::encode_accepted(out_acc, acc_buf);
        std::cout << "[order_gateway] send accepted: token="
                  << token_view(acc.user_order_token)
                  << " ref=" << acc.order_reference_number
                  << " side=" << hft::protocol::ouch42::to_char(acc.buy_sell_indicator)
                  << " qty=" << acc.order_quantity
                  << " price=" << acc.price / 10000.0
                  << "\n";
        if (!hft::net::write_all(conn.get(), acc_buf)) return false;

        for (const auto& execution : out_result.executions) {
            hft::protocol::ouch42::OrderExecutedMessage out_exec{};
            
            out_exec.message_type = 'E';
            out_exec.timestamp = hft::common::swap64(static_cast<uint64_t>(execution.timestamp));
            std::copy(execution.user_order_token.begin(), execution.user_order_token.end(), out_exec.user_order_token);
            out_exec.executed_shares = hft::common::swap32(execution.shares);
            out_exec.executed_price = hft::common::swap32(static_cast<uint32_t>(execution.price));
            out_exec.liquidity_flag = hft::protocol::ouch42::to_char(execution.role);
            out_exec.match_number = hft::common::swap64(execution.match_id);

            std::array<std::byte, sizeof(hft::protocol::ouch42::OrderExecutedMessage)> exec_buf{};
            hft::protocol::ouch42::encode_executed(out_exec, exec_buf);
            std::cout << "[order_gateway] send executed: token="
                      << token_view(execution.user_order_token)
                      << " shares=" << execution.shares
                      << " price=" << execution.price / 10000.0
                      << " match=" << execution.match_id
                      << "\n";
            if (!hft::net::write_all(conn.get(), exec_buf)) return false;
        }
    }

    return true;
}

void OrderEntryGateway::handle(hft::SocketHandle&& conn) {
    std::array<std::byte, 1> type_byte{};

    while (hft::net::read_exact(conn.get(), type_byte)) {
        const char msg_type = static_cast<char>(type_byte[0]);
        
        if (msg_type == 'O') {
            //receive order message
            std::array<std::byte, sizeof(hft::protocol::ouch42::EnterOrderMessage)-1> body{};
            if (!hft::net::read_exact(conn.get(), body)) {
                std::cerr << "[order_gateway] failed to read enter-order body\n";
                break;
            }
            auto r = hft::protocol::ouch42::decode_enter_order(body);
            if (!r.ok()) {
                std::cerr << "[order_gateway] failed to decode enter order\n";
                break;
            }

            const auto& order = r.value();
            std::cout << "[order_gateway] recv enter: token="
                      << token_view(order.user_order_token)
                      << " side=" << order.buy_sell_indicator
                      << " qty=" << hft::common::swap32(order.shares)
                      << " symbol=" << std::string_view(order.stock, 8)
                      << " price=" << hft::common::swap32(order.price) / 10000.0
                      << "\n";

            MatchResult out_result;
            engine_.process_order(r.value(), out_result);
            if (!send_result(conn, out_result)) break;

        } else if (msg_type == 'X') {
            //receive cancel message
            std::array<std::byte, sizeof(hft::protocol::ouch42::CancelOrderMessage)-1> body{};
            if (!hft::net::read_exact(conn.get(), body)) {
                std::cerr << "[order_gateway] failed to read cancel body\n";
                break;
            }
            auto r = hft::protocol::ouch42::decode_cancel_order(body);
            if (!r.ok()) {
                std::cerr << "[order_gateway] failed to decode cancel\n";
                break;
            }

            const auto& cancel = r.value();
            std::cout << "[order_gateway] recv cancel: token="
                      << token_view(cancel.user_order_token)
                      << " shares=" << hft::common::swap32(cancel.shares)
                      << "\n";
            
            MatchResult out_result;
            engine_.process_cancel_order(r.value(), out_result);
            if (!send_result(conn, out_result)) break;
            
        } else {
            std::cerr << "[order_gateway] unknown OUCH message type=" << msg_type << "\n";
            break;
        }
    }

    std::cout << "[order_gateway] client disconnected\n";
}

}  // namespace exchange::gateway
