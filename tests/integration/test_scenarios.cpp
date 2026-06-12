#include <gtest/gtest.h>
#include <cstring>
#include <array>

#include "../../trading_firm/feed_handler/FeedHandler.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/protocol/sequence.hpp"
#include "hft/itch_50.hpp"
#include "hft/endian.hpp"

using namespace hft::protocol::itch50;
using namespace hft::common;

// ── Scenario 001 ─────────────────────────────────────────────────────────────
//
// End-to-end: an ITCH AddOrder packet is built with the provided codec,
// delivered to the FeedHandler, and the IMarketDataSink must receive the
// correct BBO update.
//
// This test exercises the full provided-infrastructure path:
//   codec (encode + frame)  →  FeedHandler::handle_packet  →  IMarketDataSink
//
// It will FAIL until Group 1 implements FeedHandler::handle_packet,
// LimitOrderBook::add_order, and LimitOrderBook::get_bbo.

TEST(Scenario001, BasicMarketDataToBbo) {
    struct CaptureSink : public hft::IMarketDataSink {
        bool            received{false};
        hft::BookUpdate bbo{}; //! was BboUpdate (renamed to BookUpdate)
        //! capture in on_book_update; removed stale on_bbo_update
        void on_book_update(const hft::BookUpdate& b) override { bbo = b; received = true; }
    } sink;

    // Build a well-formed AddOrder packet using the provided codec.
    AddOrderMessage msg{};
    msg.order_reference_number = swap64(1001);
    msg.buy_sell_indicator     = 'B';
    msg.shares                 = swap32(100);
    std::memcpy(msg.stock, "ABC     ", 8);
    msg.price                  = swap32(1000100);  // $100.01 (4 implied decimals)

    std::array<std::byte, sizeof(msg)> body{};
    encode_order(msg, body);

    std::array<std::byte, 512> datagram{};
    const size_t n = frame('A', body, /*seq=*/1, datagram);

    // Deliver to FeedHandler.
    auto handler = std::make_unique<trading::feed::FeedHandler>(sink);
    handler->handle_packet(reinterpret_cast<const char*>(datagram.data()), n, hft::VenueId{1});

    ASSERT_TRUE(sink.received)
        << "FeedHandler did not call sink.on_bbo_update — implement handle_packet, "
           "add_order, and get_bbo (Group 1).";
    EXPECT_EQ(sink.bbo.bid_price, 1000100) //! Price is int64_t directly
        << "BBO bid price incorrect — check that add_order stores the price in ticks.";
    EXPECT_EQ(sink.bbo.bid_size, 100u) //! Quantity is uint32_t directly
        << "BBO bid size incorrect — check that add_order stores the quantity.";
}

// ── Scenarios 002 – 004 ───────────────────────────────────────────────────────
// These remain skipped until the respective subsystems are implemented.
// The skip messages reference the provided helpers students should use.

TEST(Scenario002, ParentOrderRoutesToTwoVenues) {
    GTEST_SKIP()
        << "TODO(group3+5): implement SmartOrderRouter::route_order, then wire "
           "StrategyEngine -> SOR -> IVenueClient x2. "
           "Use ouch42::encode_enter_order to verify child OUCH messages.";
}

TEST(Scenario003, RiskRejectsOversizedChildOrder) {
    GTEST_SKIP()
        << "TODO(group4+5): implement RiskGateway::validate_order (ERR_SIZE path), "
           "then wire SOR -> IVenueClient -> RiskGateway. "
           "Use hft::common::load_be<uint32_t> (or swap32) to read order.shares.";
}

TEST(Scenario004, FullLoopProducesExpectedFillReports) {
    GTEST_SKIP()
        << "TODO(group2+3+5): implement MatchingEngine::process_order and "
           "OrderEntryGateway::run, then wire the full loop. "
           "OEG: use hft::net::TcpListener + read_exact + write_all. "
           "OEG serialization: ouch42::decode_enter_order + encode_accepted/encode_executed.";
}
