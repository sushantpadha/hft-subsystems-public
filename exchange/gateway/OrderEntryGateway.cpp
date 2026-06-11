#include "OrderEntryGateway.hpp"
#include <iostream>
#include <thread>
#include "hft/net/tcp.hpp"
#include "hft/protocol/ouch_codec.hpp"

namespace exchange::gateway {

OrderEntryGateway::OrderEntryGateway(std::string name, int port, hft::IMatchingEngine& engine)
    : name_(std::move(name)), port_(port), engine_(engine) {}

void OrderEntryGateway::run() {
    hft::net::TcpListener listener(port_);
    if (!listener.is_valid()) { exit(EXIT_FAILURE); }

    while (true) {
        hft::SocketHandle conn = listener.accept();
        std::thread t(&OrderEntryGateway::handle, this, std::move(conn));
        t.detach();
    }
}

bool OrderEntryGateway::send_result(hft::SocketHandle& conn, const MatchResult& out_result) {
    if (out_result.rejected) {
        hft::protocol::ouch42::OrderRejectedMessage out_rej;
        out_rej.message_type = 'J';
        out_rej.timestamp = static_cast<uint64_t>(out_result.rejected->tif);

        std::array<std::byte, sizeof(hft::protocol::ouch42::OrderRejectedMessage)> rej_buf{};
        hft::protocol::ouch42::encode_rejected(out_rej, rej_buf);
        if (!hft::net::write_all(conn.get(), rej_buf)) return false;
    }

    if (out_result.cancelled) {
        hft::protocol::ouch42::OrderCancelledMessage out_can;

        std::array<std::byte, sizeof(hft::protocol::ouch42::OrderCancelledMessage)> can_buf{};
        hft::protocol::ouch42::encode_cancelled(out_can, can_buf);
        if (!hft::net::write_all(conn.get(), can_buf)) return false;
    }

    if (out_result.accepted) {
        hft::protocol::ouch42::OrderAcceptedMessage out_acc;

        std::array<std::byte, sizeof(hft::protocol::ouch42::OrderAcceptedMessage)> acc_buf{};
        hft::protocol::ouch42::encode_accepted(out_acc, acc_buf);
        if (!hft::net::write_all(conn.get(), acc_buf)) return false;

        for (auto execution : out_result.executions) {
            hft::protocol::ouch42::OrderExecutedMessage out_exec;

            std::array<std::byte, sizeof(hft::protocol::ouch42::OrderExecutedMessage)> exec_buf{};
            hft::protocol::ouch42::encode_executed(out_exec, exec_buf);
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
            if (!hft::net::read_exact(conn.get(), body)) break;
            auto r = hft::protocol::ouch42::decode_enter_order(body);
            if (!r.ok()) break;

            MatchResult out_result;
            engine_.process_order(r.value(), out_result);
            if (!send_result(conn, out_result)) break;

        } else if (msg_type == 'X') {
            //receive cancel message
            std::array<std::byte, sizeof(hft::protocol::ouch42::CancelOrderMessage)-1> body{};
            if (!hft::net::read_exact(conn.get(), body)) break;
            auto r = hft::protocol::ouch42::decode_cancel_order(body);
            if (!r.ok()) break;
            
            MatchResult out_result;
            engine_.process_cancel_order(r.value(), out_result);
            if (!send_result(conn, out_result)) break;
            
        } else break;
    }
}

}  // namespace exchange::gateway
