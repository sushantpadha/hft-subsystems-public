#include <gtest/gtest.h>
#include "../../trading_firm/feed_handler/FeedHandler.hpp"
#include "../../trading_firm/risk_gateway/RiskGateway.hpp"
#include "hft/itch_50.hpp"
#include "hft/ouch_42.hpp"
#include "hft/endian.hpp"
#include "hft/protocol/itch_codec.hpp"
#include <array>
#include <cstring>

using namespace trading::feed;
using namespace trading::risk;

TEST(FeedHandlerTest, BasicBbo) {
    struct TestSink : public hft::IMarketDataSink {
        hft::BookUpdate last_bbo; //! was BboUpdate (renamed to BookUpdate)
        //! capture in on_book_update; removed stale on_bbo_update
        void on_book_update(const hft::BookUpdate& update) override { last_bbo = update; }
    } sink;

    auto handler = std::make_unique<FeedHandler>(sink);

    using namespace hft::protocol::itch50;

    AddOrderMessage msg{};
    std::memcpy(msg.stock, "AAPL    ", 8);
    msg.buy_sell_indicator = 'B';
    msg.price = hft::common::swap32(15000); // $1.50
    msg.shares = hft::common::swap32(100);
    msg.order_reference_number = hft::common::swap64(1);

    // MoldUDP-lite framed datagram: [MoldUdpLiteHeader][MessageHeader][AddOrder]
    std::array<std::byte, sizeof(msg)> body{};
    encode_order(msg, body);
    std::array<std::byte, 512> datagram{};
    const size_t n = frame('A', body, /*seq=*/1, datagram);

    handler->handle_packet(reinterpret_cast<const char*>(datagram.data()), n, hft::VenueId{1});

    EXPECT_EQ(sink.last_bbo.bid_price, 15000);   //! Price is int64_t directly
    EXPECT_EQ(sink.last_bbo.bid_size,  100u);    //! Quantity is uint32_t directly
}

TEST(RiskGatewayTest, MaxOrderSize) {
    RiskGateway gateway(1000, 500, 100); // max size = 1000, collar = 5%, rate limit = 100
    
    hft::protocol::ouch42::EnterOrderMessage order{};
    order.shares = hft::common::swap32(500);
    
    char reason[16] = {0};
    EXPECT_TRUE(gateway.validate_order(order, reason));

    order.shares = hft::common::swap32(1500);
    EXPECT_FALSE(gateway.validate_order(order, reason));
    EXPECT_STREQ(reason, "ERR_SIZE");
}

TEST(RiskGatewayTest, PriceCollar) {
    RiskGateway gateway(1000, 500, 100); // 5% collar
    gateway.set_reference_price(hft::Price{10000}); // Ref price = $1.00

    hft::protocol::ouch42::EnterOrderMessage order{};
    order.price = hft::common::swap32(10400); // 4% higher

    char reason[16] = {0};
    EXPECT_TRUE(gateway.validate_order(order, reason));

    order.price = hft::common::swap32(10600); // 6% higher
    EXPECT_FALSE(gateway.validate_order(order, reason));
    EXPECT_STREQ(reason, "ERR_PRICE");
}

// The (limit+1)-th order within one millisecond window must be rejected with ERR_RATE.
TEST(RiskGatewayTest, RateLimitFiresAtBoundary) {
    const uint64_t max_rate = 3;
    RiskGateway gateway(10000, 10000, max_rate);

    hft::protocol::ouch42::EnterOrderMessage order{};
    order.shares = hft::common::swap32(1);
    order.price  = hft::common::swap32(10000);
    gateway.set_reference_price(hft::Price{10000});

    char reason[16] = {0};
    for (uint64_t i = 0; i < max_rate; ++i) {
        EXPECT_TRUE(gateway.validate_order(order, reason)) << "order " << i << " unexpectedly rejected";
    }

    // One more within the same window must be rejected
    EXPECT_FALSE(gateway.validate_order(order, reason)) << "rate limit did not fire";
    EXPECT_STREQ(reason, "ERR_RATE");
}

// An order that is within size, price, and rate limits must be accepted with an empty reason.
TEST(RiskGatewayTest, AcceptsCleanOrder) {
    RiskGateway gateway(1000, 500, 100);
    gateway.set_reference_price(hft::Price{10000});

    hft::protocol::ouch42::EnterOrderMessage order{};
    order.shares = hft::common::swap32(100);   // well below 1000 limit
    order.price  = hft::common::swap32(10200); // 2% above ref, inside 5% collar

    char reason[16] = "DIRTY";  // pre-fill so we verify it gets cleared
    EXPECT_TRUE(gateway.validate_order(order, reason));
    EXPECT_EQ(reason[0], '\0') << "accepted order should write empty reason";
}

// After an AddOrder of 100 followed by an OrderExecuted of 40, the published BBO
// bid size must drop to 60.
TEST(FeedHandlerTest, ExecuteReducesBboSize) {
    struct TestSink : public hft::IMarketDataSink {
        hft::BookUpdate last_bbo; //! was BboUpdate
        //! capture in on_book_update; removed stale on_bbo_update
        void on_book_update(const hft::BookUpdate& update) override { last_bbo = update; }
    } sink;

    auto handler = std::make_unique<FeedHandler>(sink);
    using namespace hft::protocol::itch50;

    // AddOrder: bid, ref=1, qty=100  (MoldUDP-lite framed, seq=1)
    {
        AddOrderMessage msg{};
        std::memcpy(msg.stock, "AAPL    ", 8);
        msg.buy_sell_indicator = 'B';
        msg.price  = hft::common::swap32(15000);
        msg.shares = hft::common::swap32(100);
        msg.order_reference_number = hft::common::swap64(1);

        std::array<std::byte, sizeof(msg)> body{};
        encode_order(msg, body);
        std::array<std::byte, 512> pkt{};
        const size_t n = frame('A', body, /*seq=*/1, pkt);
        handler->handle_packet(reinterpret_cast<const char*>(pkt.data()), n, hft::VenueId{1});
    }

    // OrderExecuted: ref=1, qty=40  (MoldUDP-lite framed, seq=2 — contiguous)
    {
        OrderExecutedMessage msg{};
        msg.order_reference_number = hft::common::swap64(1);
        msg.executed_shares = hft::common::swap32(40);

        std::array<std::byte, sizeof(msg)> body{};
        encode_order(msg, body);
        std::array<std::byte, 512> pkt{};
        const size_t n = frame('E', body, /*seq=*/2, pkt);
        handler->handle_packet(reinterpret_cast<const char*>(pkt.data()), n, hft::VenueId{1});
    }

    EXPECT_EQ(sink.last_bbo.bid_size, 60u); //! Quantity is uint32_t directly
}

// Two packets with non-consecutive sequence numbers in the MoldUdpLiteHeader
// must cause the handler to flag the book as stale.
//
// Wire format (Decision 2-B) is resolved: MoldUdpLiteHeader precedes each
// ITCH message group. This test needs a testable stale-book signal on
// FeedHandler — add is_stale(const Symbol&) -> bool to FeedHandler.hpp,
// then un-skip and implement.
TEST(FeedHandlerTest, GapDetectionFlagsStaleBook) {
    GTEST_SKIP() << "TODO(group1): add FeedHandler::is_stale(Symbol) then send "
                    "MoldUdpLiteHeader seq=1, then seq=3 (gap of 1) and assert "
                    "is_stale(symbol)==true after the second packet.";
}
