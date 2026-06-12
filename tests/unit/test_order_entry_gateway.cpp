#include <gtest/gtest.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <thread>
#include <cstring>
#include <array>
#include <chrono>

#include "../../exchange/gateway/OrderEntryGateway.hpp"
#include "hft/ouch_42.hpp"
#include "hft/interfaces/matching_engine.hpp"
#include "hft/net/tcp.hpp"
#include "hft/endian.hpp"

using namespace exchange::gateway;
using namespace hft::protocol::ouch42;
using hft::common::swap32;
using hft::common::swap64;

// ---------------------------------------------------------------------------
// Mock matching engine — returns whatever result_to_return is set to.
// ---------------------------------------------------------------------------
struct MockEngine : public hft::IMatchingEngine {
    MatchResult result_to_return;

    void process_order(const EnterOrderMessage&, MatchResult& out) override {
        out = result_to_return;
    }
    void process_cancel_order(const CancelOrderMessage&, MatchResult& out) override {
        out = result_to_return;
    }
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Connect to localhost:port, retrying until the server is ready.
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

// Read response: first byte is message_type, rest is the struct body.
template <typename T>
static std::pair<char, T> read_response(int fd) {
    char type{};
    ::recv(fd, &type, 1, MSG_WAITALL);
    T msg{};
    *reinterpret_cast<char*>(&msg) = type;
    size_t remaining = sizeof(T) - 1;
    ::recv(fd, reinterpret_cast<char*>(&msg) + 1, remaining, MSG_WAITALL);
    return {type, msg};
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------
// Each test gets a unique port so parallel or back-to-back runs don't conflict.
// The gateway's run() loops forever; we detach the thread and let it die with
// the test process. The client connection drives the single handle() call.

// An accepted enter order must produce an 'A' message with correct fields.
TEST(OrderEntryGatewayTest, EnterOrderSendsAccept) {
    constexpr uint16_t PORT = 19101;
    MockEngine engine;
    Accept acc{};
    std::copy_n("00000000100000", 14, acc.user_order_token.begin());
    acc.order_reference_number = 42;
    acc.buy_sell_indicator     = hft::Side::Buy;
    std::copy_n("AAPL    ", 8, acc.symbol.begin());
    acc.price          = 100000;
    acc.order_quantity = 10;
    acc.tif            = hft::TimeInForce::Day;
    acc.is_displayed   = true;
    acc.capacity       = hft::Capacity::Other;
    acc.timestamp      = 0;
    engine.result_to_return.accepted = acc;

    OrderEntryGateway gw{"test", PORT, engine};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0) << "could not connect to gateway";

    write_msg(sock, make_enter());
    ::shutdown(sock, SHUT_WR);

    auto [type, msg] = read_response<OrderAcceptedMessage>(sock);
    ::close(sock);

    EXPECT_EQ(type, 'A');
    EXPECT_EQ(swap32(msg.shares), 10u);
    EXPECT_EQ(swap64(msg.order_reference_number), 42u);
    EXPECT_EQ(msg.buy_sell_indicator, 'B');
}

// A rejected enter order must produce a 'J' message.
TEST(OrderEntryGatewayTest, EnterOrderSendsReject) {
    constexpr uint16_t PORT = 19102;
    MockEngine engine;
    Reject rej{};
    std::copy_n("00000000100000", 14, rej.user_order_token.begin());
    rej.reason    = hft::RejectReason::MarketClosed;
    rej.timestamp = 0;
    engine.result_to_return.rejected = rej;

    OrderEntryGateway gw{"test", PORT, engine};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0);

    write_msg(sock, make_enter());
    ::shutdown(sock, SHUT_WR);

    auto [type, msg] = read_response<OrderRejectedMessage>(sock);
    ::close(sock);

    EXPECT_EQ(type, 'J');
}

// A cancel order must produce a 'C' message with the correct share count.
TEST(OrderEntryGatewayTest, CancelOrderSendsCancelled) {
    constexpr uint16_t PORT = 19103;
    MockEngine engine;
    Cancel can{};
    std::copy_n("00000000100000", 14, can.user_order_token.begin());
    can.canceled_shares = 10;
    can.reason          = hft::CancelReason::UserRequest;
    can.timestamp       = 0;
    engine.result_to_return.cancelled = can;

    OrderEntryGateway gw{"test", PORT, engine};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0);

    write_msg(sock, make_cancel(10));
    ::shutdown(sock, SHUT_WR);

    auto [type, msg] = read_response<OrderCancelledMessage>(sock);
    ::close(sock);

    EXPECT_EQ(type, 'C');
    EXPECT_EQ(swap32(msg.canceled_shares), 10u);
}

// An accepted order that also crosses must produce 'A' then 'E'.
TEST(OrderEntryGatewayTest, EnterOrderSendsAcceptThenExecute) {
    constexpr uint16_t PORT = 19104;
    MockEngine engine;
    Accept acc{};
    std::copy_n("00000000100000", 14, acc.user_order_token.begin());
    acc.order_reference_number = 1;
    acc.buy_sell_indicator     = hft::Side::Buy;
    std::copy_n("AAPL    ", 8, acc.symbol.begin());
    acc.price = 100000; acc.order_quantity = 10;
    acc.tif = hft::TimeInForce::Day; acc.is_displayed = true;
    acc.capacity = hft::Capacity::Other; acc.timestamp = 0;
    engine.result_to_return.accepted = acc;

    Fill fill{};
    std::copy_n("00000000100000", 14, fill.user_order_token.begin());
    fill.shares   = 10;
    fill.price    = 100000;
    fill.match_id = 99;
    fill.role     = hft::LiquidityRole::Maker;
    fill.timestamp = 0;
    engine.result_to_return.executions.push_back(fill);

    OrderEntryGateway gw{"test", PORT, engine};
    std::thread([&gw]() { gw.run(); }).detach();

    int sock = connect_to(PORT);
    ASSERT_GE(sock, 0);

    write_msg(sock, make_enter());
    ::shutdown(sock, SHUT_WR);

    auto [type_a, acc_msg]  = read_response<OrderAcceptedMessage>(sock);
    auto [type_e, exec_msg] = read_response<OrderExecutedMessage>(sock);
    ::close(sock);

    EXPECT_EQ(type_a, 'A');
    EXPECT_EQ(type_e, 'E');
    EXPECT_EQ(swap32(exec_msg.executed_shares), 10u);
    EXPECT_EQ(swap64(exec_msg.match_number), 99u);
}

// An unknown message type must close the connection without crashing the gateway.
TEST(OrderEntryGatewayTest, UnknownMessageTypeClosesConnection) {
    constexpr uint16_t PORT = 19105;
    MockEngine engine;
    OrderEntryGateway gw{"test", PORT, engine};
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
