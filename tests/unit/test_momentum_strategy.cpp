#include <gtest/gtest.h>

#include "../../trading_firm/strategy/MomentumStrategy.hpp"
#include "hft/interfaces/smart_order_router.hpp"

#include <cstring>
#include <vector>

using namespace trading::strategy;

namespace {

// Mock SOR — records every ParentOrder the strategy asks to route.
struct RecordingSor : public hft::ISmartOrderRouter {
    std::vector<hft::ParentOrder> routed;
    void route_order(const hft::ParentOrder& parent,
                     hft::FixedVector<hft::ChildOrder, 16>& /*out*/) override {
        routed.push_back(parent);
    }
};

// Build a BookUpdate. Prices are in Price ticks (1 market tick = 100).
hft::BookUpdate make_book(hft::VenueId venue, const char (&sym)[9],
                          int64_t bid, int64_t ask) {
    hft::BookUpdate u{};
    u.venue_id = venue;
    std::memcpy(u.symbol.data(), sym, 8);
    u.bid_price = bid;
    u.bid_size  = 10;
    u.ask_price = ask;
    u.ask_size  = 10;
    return u;
}

constexpr int64_t TICK = 100;  // 1 market tick (0.01) in Price units

}  // namespace

// A steady upward climb (mimics momentum_MOM: mid rises ~1 tick/step)
// should produce at least one Buy order routed to the source venue.
TEST(MomentumStrategy, FiresBuyOnSustainedUptrend) {
    RecordingSor sor;
    MomentumStrategy strat;

    int64_t bid = 1'000'000, ask = bid + TICK;  // mid 1'000'050

    // warm-up: flat market to fill the windows
    for (std::size_t i = 0; i < SLOW_N; ++i)
        strat.on_update(make_book(1, "MOM     ", bid, ask), sor);

    // climb: +1 tick per step
    for (int i = 0; i < 10; ++i) {
        bid += TICK; ask += TICK;
        strat.on_update(make_book(1, "MOM     ", bid, ask), sor);
    }

    ASSERT_FALSE(sor.routed.empty())
        << "sustained uptrend should trigger a momentum signal -> routed order";
    EXPECT_EQ(sor.routed.front().side, hft::Side::Buy);
    EXPECT_EQ(sor.routed.front().tif, hft::TimeInForce::Ioc);
    EXPECT_EQ(sor.routed.front().venue_id, 1);
}

// A flat market must never fire.
TEST(MomentumStrategy, NoSignalOnFlatMarket) {
    RecordingSor sor;
    MomentumStrategy strat;
    for (int i = 0; i < 50; ++i)
        strat.on_update(make_book(1, "MOM     ", 1'000'000, 1'000'100), sor);
    EXPECT_TRUE(sor.routed.empty());
}

// Warm-up gate: no signal before the windows have enough samples.
TEST(MomentumStrategy, NoSignalDuringWarmup) {
    RecordingSor sor;
    MomentumStrategy strat;
    int64_t bid = 1'000'000, ask = bid + TICK;
    for (std::size_t i = 0; i < FAST_N - 1; ++i) {  // fewer than FAST_N updates
        bid += TICK; ask += TICK;
        strat.on_update(make_book(1, "MOM     ", bid, ask), sor);
    }
    EXPECT_TRUE(sor.routed.empty());
}
