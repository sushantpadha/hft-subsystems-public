#include <gtest/gtest.h>
#include "../../exchange/matching/MatchingEngine.hpp"
#include "hft/ouch_42.hpp"
#include "hft/endian.hpp"
#include <cstring>
#include <cstdio>

using namespace exchange::matching;
using namespace hft::protocol::ouch42;
using hft::common::swap32;

// Incoming OUCH orders are still big-endian on the wire — build them with swap32.
// MatchResult OUTPUT (Accept/Fill) is now host-order semantic structs — assert directly.
static EnterOrderMessage make_order(char side, uint32_t shares, uint32_t price,
                                    const char* stock8 = "AAPL    ") {
    static int seq = 0;
    EnterOrderMessage o{};
    o.message_type = 'O';
    o.buy_sell_indicator = side;
    o.shares = swap32(shares);
    o.price  = swap32(price);
    std::memcpy(o.stock, stock8, 8);
    std::snprintf(o.user_order_token, 14, "TOK%010d", seq++);
    return o;
}

// Any accepted order must produce an Accept carrying a non-zero exchange order id
// and echoing the original order quantity.
TEST(MatchingEngineTest, PopulatesOrderAccepted) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;

    engine.process_order(make_order('B', 10, 10000), result);

    ASSERT_TRUE(result.accepted.has_value());
    EXPECT_NE(result.accepted->order_reference_number, 0u);
    EXPECT_EQ(result.accepted->order_quantity, 10u);
}

// A single limit order into an empty book must not produce any fills.
TEST(MatchingEngineTest, RestingOrderDoesNotExecute) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;

    engine.process_order(make_order('B', 10, 10000), result);

    EXPECT_TRUE(result.executions.empty());
}

// A buy at >= the resting ask price must produce one Fill with the correct
// shares and price (host-order, no swap).
TEST(MatchingEngineTest, CrossesAndExecutes) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;
    engine.process_order(make_order('S', 10, 10000), result);
    EXPECT_TRUE(result.executions.empty());  // resting ask — no fill yet

    engine.process_order(make_order('B', 10, 10000), result);

    ASSERT_EQ(result.executions.size(), 1u);
    EXPECT_EQ(result.executions[0].shares, 10u);
    EXPECT_EQ(result.executions[0].price, 10000);
}

// A marketable buy crossing two ask levels fills the cheaper one first.
TEST(MatchingEngineTest, PriceTimePriority) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;
    engine.process_order(make_order('S', 5, 9900),  result);  // P1 — cheaper
    engine.process_order(make_order('S', 5, 10100), result);  // P2 — pricier

    engine.process_order(make_order('B', 10, 10200), result);

    ASSERT_FALSE(result.executions.empty());
    EXPECT_EQ(result.executions[0].price, 9900);  // P1 fills first
}

// A buy of 10 against a resting ask of 4 fills 4; the remaining 6 rest on the bid,
// proven by a subsequent crossing sell of 6.
TEST(MatchingEngineTest, PartialFillLeavesRemainder) {
    MatchingEngine engine{{"AAPL"}};
    MatchResult result;
    engine.process_order(make_order('S', 4, 10000), result);

    engine.process_order(make_order('B', 10, 10000), result);
    ASSERT_EQ(result.executions.size(), 1u);
    EXPECT_EQ(result.executions[0].shares, 4u);

    // 6 should be resting on the bid now
    engine.process_order(make_order('S', 6, 10000), result);
    ASSERT_EQ(result.executions.size(), 1u);
    EXPECT_EQ(result.executions[0].shares, 6u);
}

// Orders for different instruments must NOT cross each other.
TEST(MatchingEngineTest, DifferentSymbolsDoNotCross) {
    MatchingEngine engine{{"AAPL", "MSFT", "NVDA"}};
    MatchResult result;

    engine.process_order(make_order('S', 10, 10000, "AAPL    "), result);  // AAPL ask
    EXPECT_TRUE(result.executions.empty());

    engine.process_order(make_order('B', 10, 10000, "MSFT    "), result);  // MSFT buy
    EXPECT_TRUE(result.executions.empty());                                // must NOT hit AAPL

    engine.process_order(make_order('S', 10, 10000, "MSFT    "), result);  // MSFT sell
    ASSERT_EQ(result.executions.size(), 1u);
    EXPECT_EQ(result.executions[0].shares, 10u);
}
