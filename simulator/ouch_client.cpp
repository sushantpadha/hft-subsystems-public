// Minimal OUCH 4.2 client: connects over TCP and sends a single EnterOrder.
//
// Used by demo/run_socket_demo.sh to prove the order-entry path works over a
// real socket (client -> Risk Gateway, and client -> Exchange Gateway). The
// Risk Gateway only logs accept/reject (no reply); the Exchange Gateway replies
// with OrderAccepted then OrderExecuted, which this client decodes and prints.
//
// Usage: ouch_client <host> <port> <B|S> <shares> <STOCK> <price>
//   e.g. ouch_client 127.0.0.1 12346 B 100 AAPL 150.00

#include <iostream>
#include <string>
#include <cstring>
#include <cstdint>
#include <chrono>
#include <algorithm>

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <sys/time.h>

#include "hft/ouch_42.hpp"
#include "hft/endian.hpp"

using namespace hft::protocol::ouch42;
using namespace hft::common;

int main(int argc, char** argv) {
    if (argc < 7) {
        std::cerr << "Usage: " << argv[0]
                  << " <host> <port> <B|S> <shares> <STOCK> <price>\n";
        return 2;
    }
    const std::string host = argv[1];
    const int port = std::stoi(argv[2]);
    const char side = argv[3][0];
    const uint32_t shares = static_cast<uint32_t>(std::stoul(argv[4]));
    const std::string stock = argv[5];
    const uint32_t price_ticks = static_cast<uint32_t>(std::stod(argv[6]) * 10000.0);

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) { perror("socket"); return 1; }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) <= 0) {
        std::cerr << "[client] bad host: " << host << "\n";
        return 1;
    }
    if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        perror("[client] connect");
        return 1;
    }

    EnterOrderMessage order{};
    order.message_type = 'O';
    std::memset(order.user_order_token, ' ', sizeof(order.user_order_token));
    const std::string token = "TKN0000000001";
    std::memcpy(order.user_order_token, token.data(),
                std::min(token.size(), sizeof(order.user_order_token)));
    order.buy_sell_indicator = side;
    order.shares = swap32(shares);
    std::memset(order.stock, ' ', sizeof(order.stock));
    std::memcpy(order.stock, stock.data(), std::min(stock.size(), sizeof(order.stock)));
    order.price = swap32(price_ticks);
    order.time_in_force = swap32(99999);
    order.display = 'Y';
    order.capacity = 'A';
    order.intermarket_sweep = 'N';
    order.minimum_quantity = swap32(0);
    order.cross_type = 'N';
    order.customer_type = 'R';

    std::cout << "[client] -> EnterOrder " << (side == 'B' ? "BUY " : "SELL")
              << shares << " " << stock << " @ " << argv[6]
              << "  to " << host << ":" << port << "\n";
    if (send(sock, &order, sizeof(order), 0) != static_cast<ssize_t>(sizeof(order))) {
        perror("[client] send");
        close(sock);
        return 1;
    }

    // Wait briefly for any reply (the Exchange Gateway replies; the Risk
    // Gateway does not, so a timeout there is expected).
    timeval tv{};
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char buf[1024];
    bool got_any = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (std::chrono::steady_clock::now() < deadline) {
        ssize_t n = recv(sock, buf, sizeof(buf), 0);
        if (n <= 0) break;
        got_any = true;
        char type = buf[0];
        if (type == 'A') {
            std::cout << "[client] <- OrderAccepted (exchange acknowledged the order)\n";
        } else if (type == 'E') {
            std::cout << "[client] <- OrderExecuted (the order was filled)\n";
        } else if (type == 'J') {
            std::cout << "[client] <- OrderRejected\n";
        } else {
            std::cout << "[client] <- reply type '" << type << "'\n";
        }
    }
    if (!got_any) {
        std::cout << "[client] (no reply read; for the Risk Gateway that is expected"
                     " -- check its log for ACCEPT/REJECT)\n";
    }

    close(sock);
    return 0;
}
