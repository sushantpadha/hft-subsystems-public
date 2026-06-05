#include <iostream>
#include <chrono>
#include <thread>
#include <random>
#include <array>

#include "hft/itch_50.hpp"
#include "hft/endian.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/net/udp.hpp"

using namespace hft::protocol::itch50;
using namespace hft::common;

const char* MULTICAST_IP = "127.0.0.1";
const uint16_t PORT      = 12345;

const char* SYMBOLS[] = { "AAPL    ", "MSFT    ", "NVDA    ", "TSLA    ", "GOOG    " };
const int   NUM_SYMBOLS = 5;

int main() {
    hft::net::UdpSender sender{MULTICAST_IP, PORT};
    if (!sender.is_valid()) {
        std::cerr << "Failed to create UDP socket\n";
        return 1;
    }
    std::cout << "Starting ITCH 5.0 feed publisher -> "
              << MULTICAST_IP << ":" << PORT << "\n";

    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> symbol_dist(0, NUM_SYMBOLS - 1);
    std::uniform_int_distribution<> side_dist(0, 1);
    std::uniform_int_distribution<> size_dist(1, 10);
    std::uniform_int_distribution<> price_dist(100 * 10000, 500 * 10000);

    uint64_t order_ref = 1000;
    uint64_t next_seq  = 1;

    std::array<std::byte, 512> datagram{};

    while (true) {
        const int selector = std::uniform_int_distribution<>(0, 9)(gen);
        const uint64_t ns  = static_cast<uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());

        if (selector < 7) {
            AddOrderMessage msg{};
            const int sym_idx       = symbol_dist(gen);
            msg.stock_locate        = swap16(static_cast<uint16_t>(sym_idx + 1));
            msg.timestamp[0] = (ns >> 40) & 0xFF; msg.timestamp[1] = (ns >> 32) & 0xFF;
            msg.timestamp[2] = (ns >> 24) & 0xFF; msg.timestamp[3] = (ns >> 16) & 0xFF;
            msg.timestamp[4] = (ns >>  8) & 0xFF; msg.timestamp[5] =  ns        & 0xFF;
            msg.order_reference_number = swap64(++order_ref);
            msg.buy_sell_indicator     = side_dist(gen) == 0 ? 'B' : 'S';
            msg.shares                 = swap32(static_cast<uint32_t>(size_dist(gen) * 100));
            std::memcpy(msg.stock, SYMBOLS[sym_idx], 8);
            msg.price                  = swap32(static_cast<uint32_t>(price_dist(gen)));

            std::array<std::byte, sizeof(msg)> body{};
            encode_add_order(msg, body);
            const size_t n = frame('A', body, next_seq++, datagram);
            sender.send({datagram.data(), n});

        } else {
            OrderExecutedMessage msg{};
            const int sym_idx  = symbol_dist(gen);
            msg.stock_locate   = swap16(static_cast<uint16_t>(sym_idx + 1));
            msg.timestamp[0] = (ns >> 40) & 0xFF; msg.timestamp[1] = (ns >> 32) & 0xFF;
            msg.timestamp[2] = (ns >> 24) & 0xFF; msg.timestamp[3] = (ns >> 16) & 0xFF;
            msg.timestamp[4] = (ns >>  8) & 0xFF; msg.timestamp[5] =  ns        & 0xFF;
            msg.order_reference_number = swap64(
                std::uniform_int_distribution<uint64_t>(1000, order_ref)(gen));
            msg.executed_shares        = swap32(100);
            msg.match_number           = swap64(order_ref + 5000);

            std::array<std::byte, sizeof(msg)> body{};
            encode_executed(msg, body);
            const size_t n = frame('E', body, next_seq++, datagram);
            sender.send({datagram.data(), n});
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return 0;
}
