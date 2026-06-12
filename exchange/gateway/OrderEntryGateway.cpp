#include "OrderEntryGateway.hpp"

#include <iostream>
#include <thread>
#include <algorithm>
#include <array>
#include <cstring>
#include <unordered_map>
#include <cstdint>

#include "hft/net/tcp.hpp"
#include "hft/protocol/ouch_codec.hpp"
#include "hft/endian.hpp"

namespace exchange::gateway {

namespace ouch42 = hft::protocol::ouch42;

OrderEntryGateway::OrderEntryGateway(std::string name, int port, hft::IngressRing* ingress, std::size_t max_conns, ConnRegistry& reg) : 
    name_(std::move(name)), 
    port_(port),
    ingress_(ingress), 
    max_conns_(max_conns), 
    reg_(reg) {
    free_slots_.reserve(max_conns_);
    for (std::size_t i = max_conns_; i-- > 0; )
        free_slots_.push_back(static_cast<hft::ConnId>(i));
}

bool OrderEntryGateway::acquire_slot(hft::ConnId& out) {
    std::lock_guard lk(slot_mu_);
    if (free_slots_.empty()) return false;
    out = free_slots_.back();
    free_slots_.pop_back();
    return true;
}

void OrderEntryGateway::release_slot(hft::ConnId id) {
    std::lock_guard lk(slot_mu_);
    free_slots_.push_back(id);
}

void OrderEntryGateway::run() {
    hft::net::TcpListener listener(static_cast<uint16_t>(port_));
    if (!listener.is_valid()) exit(EXIT_FAILURE);

    while (true) {
        hft::SocketHandle conn = listener.accept();
        if (!conn) continue;

        hft::ConnId id;
        if (!acquire_slot(id)) {
            conn.close();
            continue;
        }

        int fd = conn.get();
        reg_.add(id, std::move(conn));
        std::thread(&OrderEntryGateway::connection_loop, this, id, fd).detach();
    }
}

void OrderEntryGateway::connection_loop(hft::ConnId id, int fd) {
    std::unordered_map<std::string, std::array<char, 8>> tok2sym;

    std::array<std::byte, 1> type_byte{};
    while (hft::net::read_exact(fd, type_byte)) {
        const char msg_type = static_cast<char>(type_byte[0]);

        if (msg_type == 'O') {
            std::array<std::byte, sizeof(ouch42::EnterOrderMessage) - 1> body{};
            if (!hft::net::read_exact(fd, body)) break;
            auto r = ouch42::decode_enter_order(body);
            if (!r.ok()) break;

            hft::WorkItem w;
            w.conn_id = id;
            w.kind    = 'O';
            w.enter   = r.value();
            std::memcpy(w.route_stock, w.enter.stock, 8);

            std::array<char, 8> sym{};
            std::memcpy(sym.data(), w.enter.stock, 8);
            tok2sym[std::string(w.enter.user_order_token, 14)] = sym;

            while (!ingress_[id].try_push(w)) {} //spin

        } else if (msg_type == 'X') {
            std::array<std::byte, sizeof(ouch42::CancelOrderMessage) - 1> body{};
            if (!hft::net::read_exact(fd, body)) break;
            auto r = ouch42::decode_cancel_order(body);
            if (!r.ok()) break;

            hft::WorkItem w;
            w.conn_id = id;
            w.kind    = 'X';
            w.cancel  = r.value();

            auto it = tok2sym.find(std::string(w.cancel.user_order_token, 14));
            if (it == tok2sym.end()) continue;   
            std::memcpy(w.route_stock, it->second.data(), 8);

            while (!ingress_[id].try_push(w)) {} //spin

        } else {
            break;
        }
    }

    while (!ingress_[id].empty()) {} //spin

    reg_.remove(id);
    release_slot(id);
}

}  // namespace exchange::gateway
