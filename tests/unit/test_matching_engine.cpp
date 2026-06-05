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
    OrderAcceptedMessage out_accept{};
    OrderExecutedMessage out_exec{};

    engine.process_order(make_order('B', 10, 10000), out_accept, out_exec);

    EXPECT_EQ(out_accept.message_type, 'A');
    EXPECT_NE(swap64(out_accept.order_reference_number), 0u);
    EXPECT_NE(out_accept.order_state, '\0');
}

// A single limit order into an empty book must not produce an execution report.
TEST(MatchingEngineTest, RestingOrderDoesNotExecute) {
    MatchingEngine engine;
    OrderAcceptedMessage out_accept{};
    OrderExecutedMessage out_exec{};

    engine.process_order(make_order('B', 10, 10000), out_accept, out_exec);

    EXPECT_EQ(out_exec.message_type, 0);
}

// A buy at >= the resting ask price must produce an OrderExecuted 'E' with the
// correct executed_shares and executed_price.
TEST(MatchingEngineTest, CrossesAndExecutes) {
    MatchingEngine engine;
    OrderAcceptedMessage acc1{};
    OrderExecutedMessage exc1{};
    engine.process_order(make_order('S', 10, 10000), acc1, exc1);
    EXPECT_EQ(exc1.message_type, 0);  // resting ask — no execution yet

    OrderAcceptedMessage acc2{};
    OrderExecutedMessage exc2{};
    engine.process_order(make_order('B', 10, 10000), acc2, exc2);

    EXPECT_EQ(exc2.message_type, 'E');
    EXPECT_EQ(swap32(exc2.executed_shares), 10u);
    EXPECT_EQ(swap32(exc2.executed_price), 10000u);
}

// A marketable buy that crosses two ask levels must fill the cheaper one first
// (price priority before time priority).
TEST(MatchingEngineTest, PriceTimePriority) {
    MatchingEngine engine;
    OrderAcceptedMessage acc{};
    OrderExecutedMessage exc{};
    engine.process_order(make_order('S', 5, 9900),  acc, exc);  // P1 — cheaper
    engine.process_order(make_order('S', 5, 10100), acc, exc);  // P2 — more expensive

    OrderAcceptedMessage acc2{};
    OrderExecutedMessage exc2{};
    engine.process_order(make_order('B', 10, 10200), acc2, exc2);

    EXPECT_EQ(exc2.message_type, 'E');
    EXPECT_EQ(swap32(exc2.executed_price), 9900u);  // P1 fills first
}

// A buy of 10 against a resting ask of 4 fills 4 immediately; the remaining 6
// rest on the bid side, proven by a subsequent crossing sell of 6.
TEST(MatchingEngineTest, PartialFillLeavesRemainder) {
    MatchingEngine engine;
    OrderAcceptedMessage acc{};
    OrderExecutedMessage exc{};
    engine.process_order(make_order('S', 4, 10000), acc, exc);

    OrderAcceptedMessage acc2{};
    OrderExecutedMessage exc2{};
    engine.process_order(make_order('B', 10, 10000), acc2, exc2);
    EXPECT_EQ(exc2.message_type, 'E');
    EXPECT_EQ(swap32(exc2.executed_shares), 4u);

    // 6 should be resting on the bid now
    OrderAcceptedMessage acc3{};
    OrderExecutedMessage exc3{};
    engine.process_order(make_order('S', 6, 10000), acc3, exc3);
    EXPECT_EQ(exc3.message_type, 'E');
    EXPECT_EQ(swap32(exc3.executed_shares), 6u);
}
