#include <gtest/gtest.h>
#include "../../trading_firm/sor/SmartOrderRouter.hpp"
#include "hft/interfaces/venue.hpp"
#include "hft/fixed_vector.hpp"
#include "hft/ouch_42.hpp"
#include "hft/endian.hpp"

using namespace trading::sor;
using hft::common::swap32;

struct MockVenueClient : public hft::IVenueClient {
    int send_count{0};
    hft::SendResult send(const hft::ChildOrder&) override {
        ++send_count;
        return hft::SendResult{hft::SendStatus::Sent};
    }
};

static hft::ParentOrder make_parent(uint32_t qty) {
    return hft::ParentOrder{
        hft::Symbol{"AAPL"},
        hft::Side::Buy,
        qty,
        hft::Price{10000}
    };
}

// A parent order routed to two registered venues must result in both venues
// receiving at least one child, and the total child quantity must equal the
// parent quantity.
TEST(SmartOrderRouterTest, SplitsParentAcrossVenues) {
    SmartOrderRouter sor;
    MockVenueClient v1, v2;
    sor.add_venue(&v1);
    sor.add_venue(&v2);

    hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8> children{};
    sor.route_order(make_parent(100), children);

    EXPECT_GT(v1.send_count, 0) << "venue 1 received no child orders";
    EXPECT_GT(v2.send_count, 0) << "venue 2 received no child orders";

    uint32_t total = 0;
    for (size_t i = 0; i < children.size(); ++i) {
        total += swap32(children[i].shares);
    }
    EXPECT_EQ(total, 100u) << "summed child qty does not equal parent qty";
}

// Each child order in out_child_orders must be a well-formed OUCH EnterOrderMessage:
// message_type 'O', correct side byte, non-zero shares, and distinct user_order_tokens.
TEST(SmartOrderRouterTest, BuildsValidOuchChildOrders) {
    SmartOrderRouter sor;
    MockVenueClient v1;
    sor.add_venue(&v1);

    hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8> children{};
    sor.route_order(make_parent(50), children);

    ASSERT_GT(children.size(), 0u) << "no child orders produced";

    for (size_t i = 0; i < children.size(); ++i) {
        EXPECT_EQ(children[i].message_type, 'O') << "child " << i << " wrong message_type";
        EXPECT_EQ(children[i].buy_sell_indicator, 'B') << "child " << i << " wrong side";
        EXPECT_GT(swap32(children[i].shares), 0u) << "child " << i << " zero shares";
    }

    // Tokens must be distinct across all children
    for (size_t i = 0; i < children.size(); ++i) {
        for (size_t j = i + 1; j < children.size(); ++j) {
            EXPECT_NE(
                std::string(children[i].user_order_token, 14),
                std::string(children[j].user_order_token, 14)
            ) << "children " << i << " and " << j << " share a token";
        }
    }
}

// With no venues registered, route_order must return cleanly and produce no children.
TEST(SmartOrderRouterTest, NoVenuesIsSafe) {
    SmartOrderRouter sor;
    hft::FixedVector<hft::protocol::ouch42::EnterOrderMessage, 8> children{};
    EXPECT_NO_FATAL_FAILURE(sor.route_order(make_parent(100), children));
    EXPECT_EQ(children.size(), 0u);
}
