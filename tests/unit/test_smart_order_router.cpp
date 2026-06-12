#include <gtest/gtest.h>
#include <cstring>
#include "../../trading_firm/sor/SmartOrderRouter.hpp"
#include "hft/interfaces/venue.hpp"
#include "hft/fixed_vector.hpp"
#include "hft/symbol.hpp"
#include "hft/endian.hpp"
#include "hft/ouch_42.hpp"

using namespace trading::sor;
using namespace hft::common;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

struct MockVenueClient : public hft::IVenueClient {
    int send_count{0};
    hft::SendResult send(const hft::ChildOrder&) override {
        ++send_count;
        return hft::SendResult{hft::SendStatus::Sent};
    }
    hft::SendResult send(const hft::CancelOrder&) override {
        ++send_count;
        return hft::SendResult{hft::SendStatus::Sent};
    }
};

static hft::ParentOrder make_parent(hft::Quantity qty, hft::Price price = 10000,
                                    hft::Side side = hft::Side::Buy,
                                    hft::VenueId venue = 0) {
    return hft::ParentOrder{hft::make_symbol("AAPL"), side, qty, price,
                            hft::TimeInForce::Day, venue};
}

// Build a minimal SOR wired to one mock venue.
struct SorFixture {
    MockVenueClient venue;
    hft::FixedVector<hft::VenueDetails, 8> details;
    SmartOrderRouter sor;

    SorFixture() : sor{details} {
        details.push_back({.id=0, .name="v0", .ip="0", .port=0, .client=&venue});
        sor.add_venue_details(details);
    }

    // Route one parent, return child_id of first child produced.
    hft::ChildOrderId route_one(hft::Quantity qty, hft::Price price = 10000) {
        hft::FixedVector<hft::ChildOrder, 16> children;
        sor.route_order(make_parent(qty, price), children);
        return children.empty() ? 0 : children[0].child_id;
    }

    // Build an OrderAcceptedMessage for a child that was already routed.
    hft::protocol::ouch42::OrderAcceptedMessage make_accepted(
            hft::ChildOrderId child_id,
            hft::OrderReferenceNumber orn,
            hft::Quantity qty,
            hft::Price price) {
        hft::protocol::ouch42::OrderAcceptedMessage msg{};
        msg.message_type = 'A';
        char buf[15]{};
        std::snprintf(buf, sizeof(buf), "%014llu", (unsigned long long)child_id);
        std::memcpy(msg.user_order_token, buf, 14);
        msg.order_reference_number = swap64(orn);
        msg.shares = swap32(qty);
        msg.price  = swap32((uint32_t)price);
        msg.buy_sell_indicator = 'B';
        return msg;
    }

    hft::protocol::ouch42::OrderExecutedMessage make_executed(
            hft::ChildOrderId child_id,
            hft::Quantity qty,
            hft::Price exec_price) {
        hft::protocol::ouch42::OrderExecutedMessage msg{};
        msg.message_type = 'E';
        char buf[15]{};
        std::snprintf(buf, sizeof(buf), "%014llu", (unsigned long long)child_id);
        std::memcpy(msg.user_order_token, buf, 14);
        msg.executed_shares = swap32(qty);
        msg.executed_price  = swap32((uint32_t)exec_price);
        return msg;
    }

    hft::protocol::ouch42::OrderCancelledMessage make_cancelled(
            hft::ChildOrderId child_id,
            hft::Quantity qty) {
        hft::protocol::ouch42::OrderCancelledMessage msg{};
        msg.message_type = 'C';
        char buf[15]{};
        std::snprintf(buf, sizeof(buf), "%014llu", (unsigned long long)child_id);
        std::memcpy(msg.user_order_token, buf, 14);
        msg.canceled_shares = swap32(qty);
        return msg;
    }

    hft::protocol::ouch42::OrderRejectedMessage make_rejected(hft::ChildOrderId child_id) {
        hft::protocol::ouch42::OrderRejectedMessage msg{};
        msg.message_type = 'J';
        char buf[15]{};
        std::snprintf(buf, sizeof(buf), "%014llu", (unsigned long long)child_id);
        std::memcpy(msg.user_order_token, buf, 14);
        msg.reject_reason = 'B';
        return msg;
    }
};

// ---------------------------------------------------------------------------
// Basic routing
// ---------------------------------------------------------------------------

TEST(SmartOrderRouterTest, BuildsValidChildOrders) {
    MockVenueClient v1, v2;
    hft::FixedVector<hft::VenueDetails, 8> details;
    details.push_back({.id=0, .name="a", .ip="0", .port=0, .client=&v1});
    details.push_back({.id=2, .name="b", .ip="0", .port=0, .client=&v2});
    SmartOrderRouter sor{details};

    hft::FixedVector<hft::ChildOrder, 16> children;
    sor.route_order(make_parent(50), children);

    ASSERT_GT(children.size(), 0u);
    for (size_t i = 0; i < children.size(); ++i) {
        EXPECT_EQ(children[i].symbol, hft::make_symbol("AAPL"));
        EXPECT_EQ(children[i].side, hft::Side::Buy);
        EXPECT_GT(children[i].quantity, 0u);
    }
    for (size_t i = 0; i < children.size(); ++i)
        for (size_t j = i + 1; j < children.size(); ++j)
            EXPECT_NE(children[i].child_id, children[j].child_id);
}

TEST(SmartOrderRouterTest, ChildIdsAreMonotonicallyIncreasing) {
    SorFixture f;
    auto id1 = f.route_one(10);
    auto id2 = f.route_one(10);
    auto id3 = f.route_one(10);
    EXPECT_LT(id1, id2);
    EXPECT_LT(id2, id3);
}

TEST(SmartOrderRouterTest, NoVenueMatchProducesNoChildren) {
    MockVenueClient v;
    hft::FixedVector<hft::VenueDetails, 8> details;
    details.push_back({.id=1, .name="v1", .ip="0", .port=0, .client=&v});
    SmartOrderRouter sor{details};

    hft::FixedVector<hft::ChildOrder, 16> children;
    sor.route_order(make_parent(10, 10000, hft::Side::Buy, /*venue=*/0), children);
    EXPECT_EQ(children.size(), 0u);
}

// ---------------------------------------------------------------------------
// ID bridge: pending → accepted → live
// ---------------------------------------------------------------------------

TEST(SmartOrderRouterTest, LookupAndClaimReturnsNulloptBeforeAccept) {
    SorFixture f;
    f.route_one(10);
    // not accepted yet — order still in pending, not in parent_to_child_
    EXPECT_FALSE(f.sor.lookup_and_claim(999).has_value());
}

TEST(SmartOrderRouterTest, LookupAndClaimSucceedsAfterAccept) {
    SorFixture f;
    auto cid = f.route_one(10, 15000);
    f.sor.on_order_accepted(f.make_accepted(cid, /*orn=*/42, 10, 15000));

    auto result = f.sor.lookup_and_claim(42);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->symbol, hft::make_symbol("AAPL"));
    EXPECT_EQ(result->side, hft::Side::Buy);
    EXPECT_EQ(result->quantity, 10u);
    EXPECT_EQ(result->price, hft::Price{15000});
}

TEST(SmartOrderRouterTest, LookupAndClaimDeduplicates) {
    SorFixture f;
    auto cid = f.route_one(10);
    f.sor.on_order_accepted(f.make_accepted(cid, 42, 10, 10000));

    EXPECT_TRUE(f.sor.lookup_and_claim(42).has_value());
    EXPECT_FALSE(f.sor.lookup_and_claim(42).has_value()); // second claim: nullopt
}

TEST(SmartOrderRouterTest, GetOrnForTokenSucceedsAfterAccept) {
    SorFixture f;
    auto cid = f.route_one(10);
    f.sor.on_order_accepted(f.make_accepted(cid, 77, 10, 10000));

    char buf[15]{};
    std::snprintf(buf, sizeof(buf), "%014llu", (unsigned long long)cid);
    hft::OrderToken tok{};
    std::memcpy(tok.data(), buf, 14);

    auto orn = f.sor.get_orn_for_token(tok);
    ASSERT_TRUE(orn.has_value());
    EXPECT_EQ(*orn, hft::OrderReferenceNumber{77});
}

// ---------------------------------------------------------------------------
// Slippage
// ---------------------------------------------------------------------------

TEST(SmartOrderRouterTest, ZeroSlippageWhenExecAtLimitPrice) {
    SorFixture f;
    auto cid = f.route_one(100, /*price=*/20000);
    f.sor.on_order_accepted(f.make_accepted(cid, 1, 100, 20000));
    f.sor.on_order_executed(f.make_executed(cid, 100, /*exec_price=*/20000));

    EXPECT_DOUBLE_EQ(f.sor.get_average_slip(), 0.0);
}

TEST(SmartOrderRouterTest, PositiveSlippageWhenExecBelowLimit) {
    SorFixture f;
    // limit=20000, exec=19000 → slip = 20000 - 19000 = 1000 per share, but
    // total_slip is per-order (not per-share), so slip = limit - exec_price
    auto cid = f.route_one(100, /*limit=*/20000);
    f.sor.on_order_accepted(f.make_accepted(cid, 1, 100, 20000));
    f.sor.on_order_executed(f.make_executed(cid, 100, /*exec_price=*/19000));

    EXPECT_GT(f.sor.get_average_slip(), 0.0);
}

TEST(SmartOrderRouterTest, NegativeSlippageWhenExecAboveLimit) {
    SorFixture f;
    auto cid = f.route_one(100, /*limit=*/20000);
    f.sor.on_order_accepted(f.make_accepted(cid, 1, 100, 20000));
    f.sor.on_order_executed(f.make_executed(cid, 100, /*exec_price=*/21000));

    EXPECT_LT(f.sor.get_average_slip(), 0.0);
}

// ---------------------------------------------------------------------------
// Fill rate
// ---------------------------------------------------------------------------

TEST(SmartOrderRouterTest, FillRateZeroBeforeAnyFills) {
    SorFixture f;
    auto cid = f.route_one(100);
    f.sor.on_order_accepted(f.make_accepted(cid, 1, 100, 10000));
    // no execution
    EXPECT_EQ(f.sor.get_fills(), 0);
}

TEST(SmartOrderRouterTest, FillRateAfterFullFill) {
    SorFixture f;
    auto cid = f.route_one(100);
    f.sor.on_order_accepted(f.make_accepted(cid, 1, 100, 10000));
    f.sor.on_order_executed(f.make_executed(cid, 100, 10000));

    EXPECT_EQ(f.sor.get_fills(), 100);
    EXPECT_DOUBLE_EQ(f.sor.get_fill_rate(), 1.0);
}

TEST(SmartOrderRouterTest, FillRateAfterPartialFill) {
    SorFixture f;
    auto cid = f.route_one(100);
    f.sor.on_order_accepted(f.make_accepted(cid, 1, 100, 10000));
    f.sor.on_order_executed(f.make_executed(cid, 40, 10000));

    EXPECT_EQ(f.sor.get_fills(), 40);
    EXPECT_DOUBLE_EQ(f.sor.get_fill_rate(), 0.4);
}

// ---------------------------------------------------------------------------
// Cancellation / rejection cleanup
// ---------------------------------------------------------------------------

TEST(SmartOrderRouterTest, CancelledOrderNotClaimable) {
    SorFixture f;
    auto cid = f.route_one(100);
    f.sor.on_order_accepted(f.make_accepted(cid, 5, 100, 10000));
    f.sor.on_order_cancelled(f.make_cancelled(cid, 100));

    EXPECT_FALSE(f.sor.lookup_and_claim(5).has_value());
}

TEST(SmartOrderRouterTest, RejectedOrderNotInPendingAfterReject) {
    SorFixture f;
    auto cid = f.route_one(100);
    f.sor.on_order_rejected(f.make_rejected(cid));

    // token_to_orn_ never populated, so get_orn_for_token returns nullopt
    char buf[15]{};
    std::snprintf(buf, sizeof(buf), "%014llu", (unsigned long long)cid);
    hft::OrderToken tok{};
    std::memcpy(tok.data(), buf, 14);
    EXPECT_FALSE(f.sor.get_orn_for_token(tok).has_value());
}

TEST(SmartOrderRouterTest, CancelReducesTotalOrders) {
    SorFixture f;
    auto cid = f.route_one(100);
    f.sor.on_order_accepted(f.make_accepted(cid, 1, 100, 10000));
    f.sor.on_order_cancelled(f.make_cancelled(cid, 60));

    // total_orders_ starts at 100 (from accept), subtract 60 → 40
    // fill_rate = fills / total_orders = 0 / 40 = 0
    EXPECT_DOUBLE_EQ(f.sor.get_fill_rate(), 0.0);
}

// ---------------------------------------------------------------------------
// Multiple concurrent orders
// ---------------------------------------------------------------------------

TEST(SmartOrderRouterTest, MultipleOrdersIndependentTracking) {
    SorFixture f;
    auto cid1 = f.route_one(50, 10000);
    auto cid2 = f.route_one(50, 12000);

    f.sor.on_order_accepted(f.make_accepted(cid1, 101, 50, 10000));
    f.sor.on_order_accepted(f.make_accepted(cid2, 102, 50, 12000));

    // claim order 2 first
    auto o2 = f.sor.lookup_and_claim(102);
    ASSERT_TRUE(o2.has_value());
    EXPECT_EQ(o2->price, hft::Price{12000});

    // order 1 still claimable
    auto o1 = f.sor.lookup_and_claim(101);
    ASSERT_TRUE(o1.has_value());
    EXPECT_EQ(o1->price, hft::Price{10000});
}
