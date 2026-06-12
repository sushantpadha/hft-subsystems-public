#include <gtest/gtest.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <thread>
#include <cstring>
#include <array>
#include <chrono>

#include "../../exchange/gateway/OrderEntryGateway.hpp"
#include "../../exchange/gateway/ConnRegistry.hpp"
#include "hft/ouch_42.hpp"
#include "hft/exchange_queue.hpp"
#include "hft/net/tcp.hpp"
#include "hft/endian.hpp"

using namespace exchange::gateway;
using namespace hft::protocol::ouch42;
using hft::common::swap32;
using hft::common::swap64;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static constexpr std::size_t MAX_CONNS = 4;

static int connect_to(uint16_t port) {
    for (int attempt = 0; attempt < 40; ++attempt) {
        int sock = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in addr{};
        addr.sin_family      = AF_INET;
        addr.sin_port        = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0)
            return sock;
        ::close(sock);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return -1;
}

static EnterOrderMessage make_enter(char side = 'B', uint32_t qty = 10,
                                    uint32_t price = 100000) {
    EnterOrderMessage msg{};
    msg.message_type       = 'O';
    msg.buy_sell_indicator = side;
    msg.shares             = swap32(qty);
    msg.price              = swap32(price);
    std::memcpy(msg.stock,            "AAPL    ", 8);
    std::memcpy(msg.user_order_token, "00000000100000", 14);
    msg.time_in_force      = swap32(99999u);
    msg.display            = 'Y';
    msg.capacity           = 'O';
    msg.intermarket_sweep  = 'N';
    msg.minimum_quantity   = 0;
    msg.cross_type         = 'N';
    msg.customer_type      = 'N';
    return msg;
}

static CancelOrderMessage make_cancel(uint32_t shares = 0) {
    CancelOrderMessage msg{};
    msg.message_type = 'X';
    std::memcpy(msg.user_order_token, "00000000100000", 14);
    msg.shares = swap32(shares);
    return msg;
}

template <typename T>
static void write_msg(int fd, const T& msg) {
    std::array<std::byte, sizeof(T)> buf{};
    std::memcpy(buf.data(), &msg, sizeof(T));
    hft::net::write_all(fd, buf);
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

// Enter order must push a WorkItem with kind='O' and correct fields onto ring.
TEST(OrderEntryGatewayTest, EnterOrderPushedToRing) {
    constexpr uint16_t PORT = 19101;
    std::array<hft::IngressRing, MAX_CONNS> rings{};
    ConnRegistry reg;

    OrderEntryGateway gw{"test", PORT, rings.data(), MAX_CONNS, reg};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0) << "could not connect to gateway";

    write_msg(sock, make_enter('B', 10, 100000));
    ::shutdown(sock, SHUT_WR);

    // Find which slot was assigned by scanning all rings.
    hft::WorkItem item{};
    bool found = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (!found && std::chrono::steady_clock::now() < deadline) {
        for (auto& r : rings) {
            if (r.try_pop(item)) { found = true; break; }
        }
        if (!found) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ::close(sock);

    ASSERT_TRUE(found) << "no WorkItem appeared in any ring";
    EXPECT_EQ(item.kind, 'O');
    EXPECT_EQ(swap32(item.enter.shares), 10u);
    EXPECT_EQ(swap32(item.enter.price), 100000u);
    EXPECT_EQ(item.enter.buy_sell_indicator, 'B');
    EXPECT_EQ(std::string(item.route_stock, 8), "AAPL    ");
}

// Cancel order must push a WorkItem with kind='X' after a prior enter establishes the token→symbol map.
TEST(OrderEntryGatewayTest, CancelOrderPushedToRing) {
    constexpr uint16_t PORT = 19102;
    std::array<hft::IngressRing, MAX_CONNS> rings{};
    ConnRegistry reg;

    OrderEntryGateway gw{"test", PORT, rings.data(), MAX_CONNS, reg};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0);

    // First send an enter to register token→symbol mapping.
    write_msg(sock, make_enter());
    // Then send a cancel.
    write_msg(sock, make_cancel(10));
    ::shutdown(sock, SHUT_WR);

    // Drain both work items.
    hft::WorkItem item1{}, item2{};
    bool found1 = false, found2 = false;
    hft::IngressRing* hit_ring = nullptr;

    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while ((!found1 || !found2) && std::chrono::steady_clock::now() < deadline) {
        for (auto& r : rings) {
            if (!found1 && r.try_pop(item1)) { found1 = true; hit_ring = &r; }
            else if (found1 && hit_ring == &r && r.try_pop(item2)) { found2 = true; }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ::close(sock);

    ASSERT_TRUE(found1) << "enter WorkItem not found";
    EXPECT_EQ(item1.kind, 'O');

    ASSERT_TRUE(found2) << "cancel WorkItem not found";
    EXPECT_EQ(item2.kind, 'X');
    EXPECT_EQ(std::string(item2.route_stock, 8), "AAPL    ");
    EXPECT_EQ(swap32(item2.cancel.shares), 10u);
}

// Unknown message type must close the connection without crashing the gateway.
TEST(OrderEntryGatewayTest, UnknownMessageTypeClosesConnection) {
    constexpr uint16_t PORT = 19103;
    std::array<hft::IngressRing, MAX_CONNS> rings{};
    ConnRegistry reg;

    OrderEntryGateway gw{"test", PORT, rings.data(), MAX_CONNS, reg};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0);

    char bad_type = 'Z';
    ::send(sock, &bad_type, 1, 0);
    ::shutdown(sock, SHUT_WR);

    // Gateway closes its end — recv should return 0 (EOF) or -1.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    char buf{};
    EXPECT_LE(::recv(sock, &buf, 1, 0), 0);
    ::close(sock);
}

// Gateway must populate route_stock correctly from the enter message symbol.
TEST(OrderEntryGatewayTest, EnterOrderRouteStockSet) {
    constexpr uint16_t PORT = 19104;
    std::array<hft::IngressRing, MAX_CONNS> rings{};
    ConnRegistry reg;

    OrderEntryGateway gw{"test", PORT, rings.data(), MAX_CONNS, reg};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0);

    auto msg = make_enter();
    std::memcpy(msg.stock, "TSLA    ", 8);
    write_msg(sock, msg);
    ::shutdown(sock, SHUT_WR);

    hft::WorkItem item{};
    bool found = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (!found && std::chrono::steady_clock::now() < deadline) {
        for (auto& r : rings) {
            if (r.try_pop(item)) { found = true; break; }
        }
        if (!found) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ::close(sock);

    ASSERT_TRUE(found);
    EXPECT_EQ(std::string(item.route_stock, 8), "TSLA    ");
}

// Sell order must arrive with correct side indicator.
TEST(OrderEntryGatewayTest, SellOrderPushedToRing) {
    constexpr uint16_t PORT = 19105;
    std::array<hft::IngressRing, MAX_CONNS> rings{};
    ConnRegistry reg;

    OrderEntryGateway gw{"test", PORT, rings.data(), MAX_CONNS, reg};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0);

    write_msg(sock, make_enter('S', 5, 200000));
    ::shutdown(sock, SHUT_WR);

    hft::WorkItem item{};
    bool found = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (!found && std::chrono::steady_clock::now() < deadline) {
        for (auto& r : rings) {
            if (r.try_pop(item)) { found = true; break; }
        }
        if (!found) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ::close(sock);

    ASSERT_TRUE(found);
    EXPECT_EQ(item.kind, 'O');
    EXPECT_EQ(item.enter.buy_sell_indicator, 'S');
    EXPECT_EQ(swap32(item.enter.shares), 5u);
    EXPECT_EQ(swap32(item.enter.price), 200000u);
}
