#include "OrderEntryGateway.hpp"
#include <iostream>

namespace exchange::gateway {

OrderEntryGateway::OrderEntryGateway(std::string name, int port, hft::IMatchingEngine& engine)
    : name_(std::move(name)), port_(port), engine_(engine) {}

void OrderEntryGateway::run() {
    // TODO(group3): Implement the inbound OUCH-over-TCP order entry gateway
    // (see README §1, subsystem 5).
    //
    // Provided helpers to use (all in common/ — no need to implement these):
    //
    //   #include "hft/net/tcp.hpp"
    //   #include "hft/protocol/ouch_codec.hpp"
    //
    //   1. LISTEN:
    //      hft::net::TcpListener listener(port_);
    //      if (!listener.is_valid()) { /* handle error */ }
    //
    //   2. ACCEPT + READ (per connection — run in a thread or loop):
    //      hft::SocketHandle conn = listener.accept();
    //
    //      // OUCH wire: first byte = message_type, rest = struct body
    //      std::array<std::byte, 1> type_byte{};
    //      while (hft::net::read_exact(conn.get(), type_byte)) {
    //          const char msg_type = static_cast<char>(type_byte[0]);
    //          if (msg_type == 'O') {
    //              std::array<std::byte, sizeof(ouch42::EnterOrderMessage)-1> body{};
    //              if (!hft::net::read_exact(conn.get(), body)) break;
    //              auto r = hft::protocol::ouch42::decode_enter_order(body);
    //              if (!r.ok()) break;
    //
    //   3. PROCESS (your work — the core lesson):
    //              ouch42::OrderAcceptedMessage out_accept{};
    //              ouch42::OrderExecutedMessage out_exec{};
    //              engine_.process_order(r.value(), out_accept, out_exec);
    //
    //   4. REPLY:
    //              std::array<std::byte, sizeof(out_accept)> acc_buf{};
    //              hft::protocol::ouch42::encode_accepted(out_accept, acc_buf);
    //              hft::net::write_all(conn.get(), acc_buf);
    //              if (out_exec.message_type == 'E') {
    //                  std::array<std::byte, sizeof(out_exec)> exec_buf{};
    //                  hft::protocol::ouch42::encode_executed(out_exec, exec_buf);
    //                  hft::net::write_all(conn.get(), exec_buf);
    //              }
    //          }
    //      }
    //
    // Tip: keep a std::thread per connection so one slow client cannot stall others.

    (void)name_;
    (void)port_;
    (void)engine_;

    std::cerr << "OrderEntryGateway::run() not implemented yet (TODO group3)\n";
}

}  // namespace exchange::gateway
