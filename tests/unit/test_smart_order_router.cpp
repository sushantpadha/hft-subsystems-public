#include <gtest/gtest.h>
#include "../../trading_firm/sor/SmartOrderRouter.hpp"
#include "hft/interfaces/venue.hpp"
#include "hft/fixed_vector.hpp"
#include "hft/symbol.hpp"

using namespace trading::sor;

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
     hft::SendResult send(const hft::ReplaceOrder&) override {
        ++send_count;
        return hft::SendResult{hft::SendStatus::Sent};
    }
};

static hft::ParentOrder make_parent(hft::Quantity qty) {
    return hft::ParentOrder{
        hft::make_symbol("AAPL"),
        hft::Side::Buy,
        qty,
        hft::Price{10000}
    };
}

// A parent order routed to two registered venues must result in both venues
// receiving at least one child, and the total child quantity must equal the
// parent quantity.
TEST(SmartOrderRouterTest, SplitsParentAcrossVenues) {
    
    MockVenueClient v1, v2;
    hft::FixedVector<hft::VenueDetails, 8> details;
    details[0].client = &v1;
    details[0].ip = 0;
    details[0].name="a";
    details[0].port=0;
    details[0].id = 1;

    details[0].client = &v2;
    details[0].ip = 0;
    details[0].name="b";
    details[0].port=1;
    details[0].id = 1;

    SmartOrderRouter sor{details};
    hft::FixedVector<hft::ChildOrder, 16> children{};
    sor.route_order(make_parent(100), children);

    EXPECT_GT(v1.send_count, 0) << "venue 1 received no child orders";
    EXPECT_GT(v2.send_count, 0) << "venue 2 received no child orders";

    hft::Quantity total = 0;
    for (size_t i = 0; i < children.size(); ++i) {
        total += children[i].quantity;
    }
    EXPECT_EQ(total, 100u) << "summed child qty does not equal parent qty";
}

// Each child order in out_child_orders must be well-formed: parent's symbol
// and side, non-zero quantity, and distinct child_ids.
TEST(SmartOrderRouterTest, BuildsValidChildOrders) {
    MockVenueClient v1, v2;
    hft::FixedVector<hft::VenueDetails, 8> details;
    details[0].client = &v1;
    details[0].ip = 0;
    details[0].name="a";
    details[0].port=0;
    details[0].id = 1;

    details[0].client = &v2;
    details[0].ip = 0;
    details[0].name="b";
    details[0].port=1;
    details[0].id = 1;

    SmartOrderRouter sor{details};
    hft::FixedVector<hft::ChildOrder, 16> children{};
    sor.route_order(make_parent(50), children);

    ASSERT_GT(children.size(), 0u) << "no child orders produced";

    for (size_t i = 0; i < children.size(); ++i) {
        EXPECT_EQ(children[i].symbol, hft::make_symbol("AAPL")) << "child " << i << " wrong symbol";
        EXPECT_EQ(children[i].side, hft::Side::Buy) << "child " << i << " wrong side";
        EXPECT_GT(children[i].quantity, 0u) << "child " << i << " zero quantity";
    }

    // child_ids must be distinct across all children
    for (size_t i = 0; i < children.size(); ++i) {
        for (size_t j = i + 1; j < children.size(); ++j) {
            EXPECT_NE(children[i].child_id, children[j].child_id)
                << "children " << i << " and " << j << " share a child_id";
        }
    }
}

// With no venues registered, route_order must return cleanly and produce no children.
TEST(SmartOrderRouterTest, NoVenuesIsSafe) {
    hft::FixedVector<hft::VenueDetails, 8> venues;
    SmartOrderRouter sor{venues};
    hft::FixedVector<hft::ChildOrder, 16> children{};
    EXPECT_NO_FATAL_FAILURE(sor.route_order(make_parent(100), children));
    EXPECT_EQ(children.size(), 0u);
}
