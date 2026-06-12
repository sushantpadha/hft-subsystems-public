#include <gtest/gtest.h>
#include "../../exchange/matching/MatchingEngine.hpp"
#include "hft/ouch_42.hpp"
#include "hft/endian.hpp"
#include "hft/types.hpp"
#include <cstring>
#include <cstdio>
#include <atomic>
#include <thread>
#include <vector>
#include <string>

using namespace exchange::matching;
using namespace hft::protocol::ouch42;
using hft::common::swap32;

// Incoming OUCH orders are big-endian on the wire — build with swap32.
// MatchResult OUTPUT (Accept/Fill) is host-order semantic structs — assert directly.
// process_order/process_cancel_order now take (msg, ConnId, SeqNo, MatchResult&).
// order_reference_number == seq, so seq must be >= 1. Every match emits TWO fills:
// a Taker leg (aggressor) and a Maker leg (resting owner).
static EnterOrderMessage make_order(char side, uint32_t shares, uint32_t price,
                                    const char* stock8 = "AAPL    ") {
    static std::atomic<int> tok{0};
    EnterOrderMessage o{};
    o.message_type = 'O';
    o.buy_sell_indicator = side;
    o.shares = swap32(shares);
    o.price  = swap32(price);
    std::memcpy(o.stock, stock8, 8);
    std::snprintf(o.user_order_token, 14, "TOK%010d", tok.fetch_add(1));
    return o;
}

TEST(MatchingEngineTest, PopulatesOrderAccepted) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;

    engine.process_order(make_order('B', 10, 10000), /*conn*/1, /*seq*/1, result);

    ASSERT_TRUE(result.accepted.has_value());
    EXPECT_NE(result.accepted->order_reference_number, 0u);
    EXPECT_EQ(result.accepted->order_quantity, 10u);
}

TEST(MatchingEngineTest, RestingOrderDoesNotExecute) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;

    engine.process_order(make_order('B', 10, 10000), 1, 1, result);

    EXPECT_TRUE(result.executions.empty());
}

// A buy crossing a resting ask produces ONE trade = TWO fills (taker + maker).
TEST(MatchingEngineTest, CrossesAndExecutes) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;
    engine.process_order(make_order('S', 10, 10000), 1, 1, result);
    EXPECT_TRUE(result.executions.empty());  // resting ask — no fill yet

    engine.process_order(make_order('B', 10, 10000), 2, 2, result);

    ASSERT_EQ(result.executions.size(), 2u);            // taker + maker
    EXPECT_EQ(result.executions[0].role, hft::LiquidityRole::Taker);
    EXPECT_EQ(result.executions[1].role, hft::LiquidityRole::Maker);
    EXPECT_EQ(result.executions[0].shares, 10u);
    EXPECT_EQ(result.executions[0].price, 10000);
    EXPECT_EQ(result.executions[0].match_id, result.executions[1].match_id);  // same trade
}

// Marketable buy crossing two ask levels fills the cheaper first.
TEST(MatchingEngineTest, PriceTimePriority) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;
    engine.process_order(make_order('S', 5, 9900),  1, 1, result);  // P1 — cheaper
    engine.process_order(make_order('S', 5, 10100), 1, 2, result);  // P2 — pricier

    engine.process_order(make_order('B', 10, 10200), 2, 3, result);

    ASSERT_EQ(result.executions.size(), 4u);            // 2 trades × (taker+maker)
    EXPECT_EQ(result.executions[0].price, 9900);        // cheaper level fills first
}

// Buy of 10 vs resting ask of 4 fills 4; remaining 6 rests, proven by a later sell of 6.
TEST(MatchingEngineTest, PartialFillLeavesRemainder) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;
    engine.process_order(make_order('S', 4, 10000), 1, 1, result);

    engine.process_order(make_order('B', 10, 10000), 2, 2, result);
    ASSERT_EQ(result.executions.size(), 2u);            // taker + maker
    EXPECT_EQ(result.executions[0].shares, 4u);

    engine.process_order(make_order('S', 6, 10000), 3, 3, result);
    ASSERT_EQ(result.executions.size(), 2u);
    EXPECT_EQ(result.executions[0].shares, 6u);
}

TEST(MatchingEngineTest, DifferentSymbolsDoNotCross) {
    MatchingEngine engine{{"AAPL", "MSFT", "NVDA"}};
    MatchResult result;

    engine.process_order(make_order('S', 10, 10000, "AAPL    "), 1, 1, result);  // AAPL ask
    EXPECT_TRUE(result.executions.empty());

    engine.process_order(make_order('B', 10, 10000, "MSFT    "), 2, 2, result);  // MSFT buy
    EXPECT_TRUE(result.executions.empty());                                      // must NOT hit AAPL

    engine.process_order(make_order('S', 10, 10000, "MSFT    "), 3, 3, result);  // MSFT sell
    ASSERT_EQ(result.executions.size(), 2u);            // crosses the MSFT buy → taker + maker
    EXPECT_EQ(result.executions[0].shares, 10u);
}

// The maker leg is routed to the RESTING owner's connection, not the aggressor's.
TEST(MatchingEngineTest, MakerLegRoutedToRestingOwner) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;

    engine.process_order(make_order('S', 10, 10000), /*conn*/7, 1, result);  // rests, owner = conn 7
    engine.process_order(make_order('B', 10, 10000), /*conn*/9, 2, result);  // aggressor = conn 9

    ASSERT_EQ(result.executions.size(), 2u);
    const Fill& taker = result.executions[0].role == hft::LiquidityRole::Taker
                            ? result.executions[0] : result.executions[1];
    const Fill& maker = result.executions[0].role == hft::LiquidityRole::Maker
                            ? result.executions[0] : result.executions[1];
    EXPECT_EQ(taker.conn_id, 9u);   // aggressor
    EXPECT_EQ(maker.conn_id, 7u);   // resting owner — different socket
}

TEST(MatchingEngineTest, CancelRemovesRestingOrder) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;

    auto buy = make_order('B', 10, 10000);
    engine.process_order(buy, 1, 1, result);
    ASSERT_TRUE(result.accepted.has_value());

    CancelOrderMessage cancel{};
    cancel.message_type = 'X';
    std::memcpy(cancel.user_order_token, buy.user_order_token, 14);
    cancel.shares = swap32(0);                          // full cancel
    engine.process_cancel_order(cancel, 1, 2, result);
    ASSERT_TRUE(result.cancelled.has_value());

    engine.process_order(make_order('S', 10, 10000), 2, 3, result);
    EXPECT_TRUE(result.executions.empty());             // bid is gone → no cross
}

// Architecture invariant: K INDEPENDENT engine instances (one per worker) run in
// parallel with NO shared state → race-free by construction. Each thread owns its
// own engine, as the sharded sequencer model does.
TEST(MatchingEngineTest, ParallelIndependentEnginesNoRace) {
    constexpr int T = 8, ITERS = 2000;
    std::atomic<int> accepts{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < T; ++t) {
        threads.emplace_back([&, t] {
            std::string sym = "SYM" + std::to_string(t);
            sym.resize(8, ' ');
            MatchingEngine engine{{sym}};               // OWN engine per thread
            for (int k = 0; k < ITERS; ++k) {
                MatchResult r;
                engine.process_order(
                    make_order((k & 1) ? 'B' : 'S', 10, 10000 + (k % 50), sym.c_str()),
                    static_cast<hft::ConnId>(t),
                    static_cast<hft::SeqNo>(k + 1),     // distinct per order within this engine
                    r);
                if (r.accepted.has_value()) accepts.fetch_add(1);
            }
        });
    }
    for (auto& th : threads) th.join();
    EXPECT_EQ(accepts.load(), T * ITERS);
}
