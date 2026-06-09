#include <gtest/gtest.h>
#include "../../exchange/matching/MatchingEngine.hpp"
#include "hft/ouch_42.hpp"
#include "hft/endian.hpp"
#include <cstring>
#include <cstdio>

using namespace exchange::matching;
using namespace hft::protocol::ouch42;
using hft::common::swap32;
using hft::common::swap64;

static EnterOrderMessage make_order(char side, uint32_t shares, uint32_t price) {
    static int seq = 0;
    EnterOrderMessage o{};
    o.message_type = 'O';
    o.buy_sell_indicator = side;
    o.shares = swap32(shares);
    o.price  = swap32(price);
    std::memcpy(o.stock, "AAPL    ", 8);
    std::snprintf(o.user_order_token, 14, "TOK%010d", seq++);
    return o;
}

// After any order, the acceptance message must carry message_type 'A',
// a non-zero exchange-assigned order_reference_number, and a non-null order_state.
TEST(MatchingEngineTest, PopulatesOrderAccepted) {
    MatchingEngine engine;
    MatchResult result;

    engine.process_order(make_order('B', 10, 10000), result);

    ASSERT_TRUE(result.accepted.has_value());
    EXPECT_EQ(result.accepted->message_type, 'A');
    EXPECT_NE(swap64(result.accepted->order_reference_number), 0u);
    EXPECT_NE(result.accepted->order_state, '\0');
}

// A single limit order into an empty book must not produce an execution report.
TEST(MatchingEngineTest, RestingOrderDoesNotExecute) {
    MatchingEngine engine;
    MatchResult result;

    engine.process_order(make_order('B', 10, 10000), result);

    EXPECT_TRUE(result.executions.empty());
}

// A buy at >= the resting ask price must produce an OrderExecuted 'E' with the
// correct executed_shares and executed_price.
TEST(MatchingEngineTest, CrossesAndExecutes) {
    MatchingEngine engine;
    MatchResult result;
    engine.process_order(make_order('S', 10, 10000), result);
    EXPECT_TRUE(result.executions.empty());  // resting ask — no execution yet

    engine.process_order(make_order('B', 10, 10000), result);

    ASSERT_EQ(result.executions.size(), 1u);
    EXPECT_EQ(result.executions[0].message_type, 'E');
    EXPECT_EQ(swap32(result.executions[0].executed_shares), 10u);
    EXPECT_EQ(swap32(result.executions[0].executed_price), 10000u);
}

// A marketable buy that crosses two ask levels must fill the cheaper one first
// (price priority before time priority).
TEST(MatchingEngineTest, PriceTimePriority) {
    MatchingEngine engine;
    MatchResult result;
    engine.process_order(make_order('S', 5, 9900),  result);  // P1 — cheaper
    engine.process_order(make_order('S', 5, 10100), result);  // P2 — more expensive

    engine.process_order(make_order('B', 10, 10200), result);

    ASSERT_FALSE(result.executions.empty());
    EXPECT_EQ(result.executions[0].message_type, 'E');
    EXPECT_EQ(swap32(result.executions[0].executed_price), 9900u);  // P1 fills first
}

// A buy of 10 against a resting ask of 4 fills 4 immediately; the remaining 6
// rest on the bid side, proven by a subsequent crossing sell of 6.
TEST(MatchingEngineTest, PartialFillLeavesRemainder) {
    MatchingEngine engine;
    MatchResult result;
    engine.process_order(make_order('S', 4, 10000), result);

    engine.process_order(make_order('B', 10, 10000), result);
    ASSERT_EQ(result.executions.size(), 1u);
    EXPECT_EQ(result.executions[0].message_type, 'E');
    EXPECT_EQ(swap32(result.executions[0].executed_shares), 4u);

    // 6 should be resting on the bid now
    engine.process_order(make_order('S', 6, 10000), result);
    ASSERT_EQ(result.executions.size(), 1u);
    EXPECT_EQ(result.executions[0].message_type, 'E');
    EXPECT_EQ(swap32(result.executions[0].executed_shares), 6u);
}
