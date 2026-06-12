#include <gtest/gtest.h>

#include "../../trading_firm/strategy/strategies/OrderBookImbalance.hpp"
#include "../../trading_firm/strategy/StrategyEngine.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/feed_handler.hpp"
#include "hft/timestamp.hpp"

#include <array>
#include <cstring>
#include <vector>

using namespace trading::strategy;

namespace {

struct RecordingSor : public hft::ISmartOrderRouter {
    std::vector<hft::ParentOrder> routed;
    void route_order(const hft::ParentOrder& parent,
                     hft::FixedVector<hft::ChildOrder, 16>& out) override {
        routed.push_back(parent);
        hft::ChildOrder c{};
        c.child_id = routed.size();
        c.symbol   = parent.symbol;
        c.side     = parent.side;
        c.price    = parent.limit_price;
        c.quantity = parent.qty;
        c.venue_id = parent.venue_id;
        out.push_back(c);
    }
    void route_order(const hft::CancelOrder&, hft::FixedVector<hft::CancelOrder, 16>&) override {}
    std::optional<hft::ChildOrder> lookup_and_claim(hft::OrderReferenceNumber) override { return std::nullopt; }
    std::optional<hft::OrderReferenceNumber> get_orn_for_token(const hft::OrderToken&) override { return std::nullopt; }
};

// Mock venue with MUTABLE per-level depth — SEContext::imbalance reads depth_qty,
// so the test injects imbalance by setting bid_q / ask_q.
struct MockVenue : public hft::IVenueState {
    hft::VenueId vid_;
    hft::Quantity bid_q{10};   // per-level resting bid qty
    hft::Quantity ask_q{10};   // per-level resting ask qty
    explicit MockVenue(hft::VenueId v) : vid_(v) {}

    hft::VenueId  venue_id() const noexcept override { return vid_; }
    bool          is_stale() const noexcept override { return false; }
    hft::SymbolId lookup_symbol(const hft::Symbol&) const noexcept override { return 0; }
    hft::BookUpdate build_update(const hft::Symbol&, uint64_t,
                                 const hft::ExecutionFill&) const override { return {}; }
    hft::DepthEntry depth_at(const hft::Symbol&, hft::Side s, int) const override {
        return hft::DepthEntry{0, s == hft::Side::Buy ? bid_q : ask_q};
    }
    bool add_order(const hft::Symbol&, hft::Side, hft::OrderId, hft::Price, hft::Quantity) override { return true; }
    hft::ExecutionFill execute_order(hft::OrderId, hft::Quantity) override { return {}; }
    bool cancel_order(hft::OrderId) override { return true; }
    void set_stale(bool) override {}
};

constexpr int64_t TICK = 100;

hft::BookUpdate make_book(hft::VenueId venue, const char (&sym)[9],
                          int64_t bid, int64_t ask,
                          hft::Quantity buy_flow_qty = 0) {
    hft::BookUpdate u{};
    u.venue_id = venue;
    std::memcpy(u.symbol.data(), sym, 8);
    u.bid_price = bid; u.bid_size = 10;
    u.ask_price = ask; u.ask_size = 10;
    if (buy_flow_qty > 0) {
        u.last_trade_qty   = buy_flow_qty;
        u.last_trade_price = ask;
        u.aggressor_side   = hft::Side::Buy;
    }
    u.recv_ns = hft::now();
    return u;
}

struct Harness {
    MockVenue        venue{1};
    RecordingSor     sor;
    StrategyEngine   se{sor};
    OrderBookImbalance strat;

    Harness() : strat(se.ctx()) {
        std::array<const hft::IVenueState*, 1> states{&venue};
        se.init_from(states);
        se.add_strategy(&strat);
    }
    void feed(const hft::BookUpdate& u) { se.on_book_update(u); }
};

constexpr int64_t BID = 1'000'100;  // 100.01
constexpr int64_t ASK = 1'000'200;  // 100.02

}  // namespace

// Persistent bid-heavy imbalance + aggressive buy flow -> Buy at ask+DELTA.
TEST(ImbalanceStrategy, FiresBuyOnPersistentImbalanceWithFlow) {
    Harness h;

    // activate the venue with balanced book (imbalance 0.5, no fire)
    for (int i = 0; i < 6; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK));
    ASSERT_TRUE(h.sor.routed.empty());

    // plant imbalance: bids dominate (40 vs 10 -> 0.80), with aggressive buy flow
    h.venue.bid_q = 40; h.venue.ask_q = 10;
    for (int i = 0; i < 4; ++i)   // build persistence past K, flow past FLOW_MIN
        h.feed(make_book(1, "ABC     ", BID, ASK, /*buy_flow_qty=*/20));

    ASSERT_FALSE(h.sor.routed.empty())
        << "persistent imbalance + buy flow should fire a Buy";
    EXPECT_EQ(h.sor.routed.front().side, hft::Side::Buy);
    EXPECT_EQ(h.sor.routed.front().venue_id, 1);
    EXPECT_EQ(h.sor.routed.front().limit_price, ASK + 100);  // ask + DELTA(1 tick)
}

// Balanced book must never fire.
TEST(ImbalanceStrategy, NoFireOnBalancedBook) {
    Harness h;
    for (int i = 0; i < 50; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK, 20));  // flow but no imbalance
    EXPECT_TRUE(h.sor.routed.empty());
}

// Decoy: persistent imbalance but NO aggressive flow (bids planted then would
// cancel) -> flow confirm vetoes entry.
TEST(ImbalanceStrategy, NoFireOnImbalanceWithoutFlow) {
    Harness h;
    for (int i = 0; i < 6; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK));
    h.venue.bid_q = 40; h.venue.ask_q = 10;
    for (int i = 0; i < 10; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK));  // imbalance, zero flow
    EXPECT_TRUE(h.sor.routed.empty())
        << "imbalance without aggressive buy flow is the cancel-decoy -> no fire";
}

// Persistence gate: a one-tick imbalance spike (< K) must not fire.
TEST(ImbalanceStrategy, NoFireBelowPersistenceThreshold) {
    Harness h;
    for (int i = 0; i < 6; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK));
    h.venue.bid_q = 40; h.venue.ask_q = 10;
    h.feed(make_book(1, "ABC     ", BID, ASK, 20));   // single imbalanced tick
    h.feed(make_book(1, "ABC     ", BID, ASK, 20));   // two (< K=3)
    EXPECT_TRUE(h.sor.routed.empty());
}

// has_pending_ blocks re-entry while order is live.
TEST(ImbalanceStrategy, BlockedWhilePending) {
    Harness h;
    for (int i = 0; i < 6; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK));
    h.venue.bid_q = 40; h.venue.ask_q = 10;
    for (int i = 0; i < 4; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK, 20));
    const std::size_t after_first = h.sor.routed.size();
    ASSERT_GT(after_first, 0u);

    // imbalance persists — further fires must be blocked
    for (int i = 0; i < 6; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK, 20));
    EXPECT_EQ(h.sor.routed.size(), after_first)
        << "has_pending_ must block additional orders on same imbalance";
}

// Callback clears pending, allowing re-entry on fresh imbalance.
TEST(ImbalanceStrategy, ReArmsAfterCallback) {
    Harness h;
    for (int i = 0; i < 6; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK));
    h.venue.bid_q = 40; h.venue.ask_q = 10;
    for (int i = 0; i < 4; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK, 20));
    const std::size_t after_first = h.sor.routed.size();
    ASSERT_GT(after_first, 0u);

    hft::protocol::ouch42::OrderExecutedMessage exec{};
    h.strat.on_order_executed(exec);

    for (int i = 0; i < 4; ++i)
        h.feed(make_book(1, "ABC     ", BID, ASK, 20));
    EXPECT_GT(h.sor.routed.size(), after_first)
        << "should re-arm and fire after execution callback";
}
