#include <gtest/gtest.h>

#include "../../trading_firm/strategy/strategies/MomentumStrategy.hpp"
#include "../../trading_firm/strategy/StrategyEngine.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/feed_handler.hpp"
#include "hft/timestamp.hpp"

#include <array>
#include <cstring>
#include <vector>

using namespace trading::strategy;

namespace {

// Mock SOR — records every ParentOrder the strategy asks to route.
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

// Mock venue — one venue id, single interned symbol (sid 0), balanced depth.
// The new strategy reads metrics from SEContext, which needs a registered
// IVenueState to intern symbols and answer depth queries.
struct MockVenue : public hft::IVenueState {
    hft::VenueId vid_;
    explicit MockVenue(hft::VenueId v) : vid_(v) {}

    hft::VenueId  venue_id() const noexcept override { return vid_; }
    bool          is_stale() const noexcept override { return false; }
    hft::SymbolId lookup_symbol(const hft::Symbol&) const noexcept override { return 0; }
    hft::BookUpdate build_update(const hft::Symbol&, uint64_t,
                                 const hft::ExecutionFill&) const override { return {}; }
    hft::DepthEntry depth_at(const hft::Symbol&, hft::Side, int) const override { return {}; }
    bool add_order(const hft::Symbol&, hft::Side, hft::OrderId, hft::Price, hft::Quantity) override { return true; }
    hft::ExecutionFill execute_order(hft::OrderId, hft::Quantity) override { return {}; }
    bool cancel_order(hft::OrderId) override { return true; }
    void set_stale(bool) override {}
};

// Build a BookUpdate. Prices in Price ticks (1 market tick = 100).
// buy_flow_qty>0 stamps an aggressive buy print so SEContext::signed_flow rises.
hft::BookUpdate make_book(hft::VenueId venue, const char (&sym)[9],
                          int64_t bid, int64_t ask,
                          hft::Quantity buy_flow_qty = 0) {
    hft::BookUpdate u{};
    u.venue_id = venue;
    std::memcpy(u.symbol.data(), sym, 8);
    u.bid_price = bid;
    u.bid_size  = 10;
    u.ask_price = ask;
    u.ask_size  = 10;
    if (buy_flow_qty > 0) {
        u.last_trade_qty  = buy_flow_qty;
        u.last_trade_price = ask;
        u.aggressor_side  = hft::Side::Buy;
    }
    u.recv_ns = hft::now();   // fresh
    return u;
}

constexpr int64_t TICK = 100;  // 1 market tick (0.01) in Price units

// Wire StrategyEngine -> SEContext -> MomentumStrategy, all sharing one venue.
struct Harness {
    MockVenue                      venue{1};
    RecordingSor                   sor;
    StrategyEngine                 se{sor};
    MomentumStrategy               mom;

    Harness() : mom(se.ctx()) {
        std::array<const hft::IVenueState*, 1> states{&venue};
        se.init_from(states);
        se.add_strategy(&mom);   // hands router over per IStrategy contract
    }
    void feed(const hft::BookUpdate& u) { se.on_book_update(u); }
};

}  // namespace

// A steady uptrend driven by aggressive buys (mimics the MOM scenario:
// ~+1 tick/step, ~10 shares of buy flow per step) should route a Buy.
TEST(MomentumStrategy, FiresBuyOnSustainedUptrend) {
    Harness h;
    int64_t bid = 1'000'000, ask = bid + TICK;

    // warm-up: flat, no flow, to fill the rolling windows
    for (std::size_t i = 0; i < SEContext::WINDOW_SLOW; ++i)
        h.feed(make_book(1, "MOM     ", bid, ask));

    // climb: +1 tick/step with 10 shares of aggressive buy flow each
    for (int i = 0; i < 12; ++i) {
        bid += TICK; ask += TICK;
        h.feed(make_book(1, "MOM     ", bid, ask, /*buy_flow_qty=*/10));
    }

    ASSERT_FALSE(h.sor.routed.empty())
        << "sustained uptrend with buy flow should trigger a momentum Buy";
    EXPECT_EQ(h.sor.routed.front().side, hft::Side::Buy);
    EXPECT_EQ(h.sor.routed.front().tif, hft::TimeInForce::Ioc);
    EXPECT_EQ(h.sor.routed.front().venue_id, 1);
}

// Flat market must never fire.
TEST(MomentumStrategy, NoSignalOnFlatMarket) {
    Harness h;
    for (int i = 0; i < 50; ++i)
        h.feed(make_book(1, "MOM     ", 1'000'000, 1'000'100));
    EXPECT_TRUE(h.sor.routed.empty());
}

// Warm-up gate: no signal before the slow window is full.
TEST(MomentumStrategy, NoSignalDuringWarmup) {
    Harness h;
    int64_t bid = 1'000'000, ask = bid + TICK;
    for (std::size_t i = 0; i < SEContext::WINDOW_SLOW - 1; ++i) {
        bid += TICK; ask += TICK;
        h.feed(make_book(1, "MOM     ", bid, ask, 10));
    }
    EXPECT_TRUE(h.sor.routed.empty());
}

// Flow filter: an uptrend with NO aggressive buy flow must not fire
// (this is the decoy/fakeout guard).
TEST(MomentumStrategy, NoSignalWithoutFlow) {
    Harness h;
    int64_t bid = 1'000'000, ask = bid + TICK;
    for (std::size_t i = 0; i < SEContext::WINDOW_SLOW; ++i)
        h.feed(make_book(1, "MOM     ", bid, ask));
    for (int i = 0; i < 12; ++i) {
        bid += TICK; ask += TICK;
        h.feed(make_book(1, "MOM     ", bid, ask));  // price rises, no flow
    }
    EXPECT_TRUE(h.sor.routed.empty())
        << "trend without aggressive buy flow should be vetoed by FLOW_MIN";
}

// has_pending_ gate: once an order fires, further signals are blocked until a
// callback clears pending.
TEST(MomentumStrategy, BlockedWhilePending) {
    Harness h;
    int64_t bid = 1'000'000, ask = bid + TICK;

    for (std::size_t i = 0; i < SEContext::WINDOW_SLOW; ++i)
        h.feed(make_book(1, "MOM     ", bid, ask));

    for (int i = 0; i < 12; ++i) {
        bid += TICK; ask += TICK;
        h.feed(make_book(1, "MOM     ", bid, ask, 10));
    }
    const std::size_t after_first = h.sor.routed.size();
    ASSERT_GT(after_first, 0u) << "first signal should fire";

    // continue trend — should be blocked by has_pending_
    for (int i = 0; i < 8; ++i) {
        bid += TICK; ask += TICK;
        h.feed(make_book(1, "MOM     ", bid, ask, 10));
    }
    EXPECT_EQ(h.sor.routed.size(), after_first)
        << "has_pending_ must block subsequent fires until callback clears it";
}

// Callback clears pending and allows re-entry.
TEST(MomentumStrategy, ReArmsAfterCallback) {
    Harness h;
    int64_t bid = 1'000'000, ask = bid + TICK;

    for (std::size_t i = 0; i < SEContext::WINDOW_SLOW; ++i)
        h.feed(make_book(1, "MOM     ", bid, ask));
    for (int i = 0; i < 12; ++i) {
        bid += TICK; ask += TICK;
        h.feed(make_book(1, "MOM     ", bid, ask, 10));
    }
    const std::size_t after_first = h.sor.routed.size();
    ASSERT_GT(after_first, 0u);

    // simulate fill callback → clears has_pending_
    hft::protocol::ouch42::OrderExecutedMessage exec{};
    h.mom.on_order_executed(exec);

    // new trend burst should fire again
    for (int i = 0; i < 4; ++i) {
        bid += TICK; ask += TICK;
        h.feed(make_book(1, "MOM     ", bid, ask, 10));
    }
    EXPECT_GT(h.sor.routed.size(), after_first)
        << "strategy should re-arm and fire after execution callback";
}
