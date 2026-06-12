// GTest-based verification harness for CrossVenueStrategy.
//
// Exercises the strategy through the real StrategyEngine -> SEContext path,
// using mock IVenueState / ISmartOrderRouter implementations.

#include <gtest/gtest.h>

#include "../../trading_firm/strategy/strategies/CrossVenue.hpp"
#include "../../trading_firm/strategy/StrategyEngine.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/feed_handler.hpp"
#include "hft/timestamp.hpp"

#include <array>
#include <chrono>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace trading::strategy;

namespace {

struct RecordingSor : public hft::ISmartOrderRouter {
    std::vector<hft::ParentOrder> routed;
    void route_order(const hft::ParentOrder& parent,
                     hft::FixedVector<hft::ChildOrder, 16>& /*out*/) override {
        routed.push_back(parent);
    }
    void route_order(const hft::CancelOrder&, hft::FixedVector<hft::CancelOrder, 16>&) override {}
    std::optional<hft::ChildOrder> lookup_and_claim(hft::OrderReferenceNumber) override { return std::nullopt; }
    std::optional<hft::OrderReferenceNumber> get_orn_for_token(const hft::OrderToken&) override { return std::nullopt; }
};

struct MockVenue : public hft::IVenueState {
    hft::VenueId vid_;
    std::map<std::string, hft::SymbolId> symtab_;

    explicit MockVenue(hft::VenueId v) : vid_(v) {}

    void map_symbol(const char (&sym)[9], hft::SymbolId sid) {
        symtab_[std::string(sym, 8)] = sid;
    }

    hft::VenueId  venue_id() const noexcept override { return vid_; }
    bool          is_stale() const noexcept override { return false; }
    hft::SymbolId lookup_symbol(const hft::Symbol& s) const noexcept override {
        auto it = symtab_.find(std::string(s.data(), s.size()));
        return it == symtab_.end() ? hft::SymbolId(0) : it->second;
    }
    hft::BookUpdate build_update(const hft::Symbol&, uint64_t,
                                 const hft::ExecutionFill&) const override { return {}; }
    hft::DepthEntry depth_at(const hft::Symbol&, hft::Side, int) const override { return {}; }
    bool add_order(const hft::Symbol&, hft::Side, hft::OrderId, hft::Price, hft::Quantity) override { return true; }
    hft::ExecutionFill execute_order(hft::OrderId, hft::Quantity) override { return {}; }
    bool cancel_order(hft::OrderId) override { return true; }
    void set_stale(bool) override {}
};

hft::BookUpdate make_book(hft::VenueId venue, const char (&sym)[9],
                          int64_t bid, int64_t ask,
                          uint32_t bid_sz = 10, uint32_t ask_sz = 10) {
    hft::BookUpdate u{};
    u.venue_id = venue;
    std::memcpy(u.symbol.data(), sym, 8);
    u.bid_price = bid;
    u.bid_size  = bid_sz;
    u.ask_price = ask;
    u.ask_size  = ask_sz;
    u.recv_ns   = hft::now();
    return u;
}

template <class H>
void warmup(H& h, hft::VenueId v, const char (&sym)[9], int64_t bid, int64_t ask) {
    for (int i = 0; i < SEContext::ACTIVE_CNT_THRESHOLD + 1; ++i)
        h.feed(make_book(v, sym, bid, ask));
}

template <int NVENUES>
struct Harness {
    std::vector<MockVenue> venues;
    RecordingSor           sor;
    StrategyEngine         se;
    CrossVenueStrategy     cv;

    Harness() : se(sor), cv(se.ctx()) {
        venues.reserve(NVENUES);
        for (int i = 0; i < NVENUES; ++i) venues.emplace_back(hft::VenueId(i + 1));
        std::vector<const hft::IVenueState*> states;
        for (auto& v : venues) states.push_back(&v);
        se.init_from(states);
        se.add_strategy(&cv);
    }
    void feed(const hft::BookUpdate& u) { se.on_book_update(u); }
    void map_all(const char (&sym)[9], hft::SymbolId sid) {
        for (auto& v : venues) v.map_symbol(sym, sid);
    }
};

}  // namespace

// ---------------------------------------------------------------------------
// Happy path
// ---------------------------------------------------------------------------

TEST(CrossVenueStrategy, FiresOnSustainedDislocation_BuysLaggingVenue) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1010, 1011);
    warmup(h, 2, "ARB     ",  999, 1000);
    size_t before = h.sor.routed.size();
    h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 1
    h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 2 -> fire
    ASSERT_GT(h.sor.routed.size(), before) << "no order routed after persist";
    ASSERT_EQ(h.sor.routed.size(), before + 2) << "expected exactly 2 orders (buy+sell leg)";
    const auto& buy_o  = h.sor.routed[before];
    const auto& sell_o = h.sor.routed[before + 1];
    EXPECT_EQ(buy_o.side,        hft::Side::Buy);
    EXPECT_EQ(buy_o.tif,         hft::TimeInForce::Ioc);
    EXPECT_EQ(buy_o.venue_id,    hft::VenueId{2});
    EXPECT_EQ(buy_o.limit_price, 1000);
    EXPECT_EQ(buy_o.qty,         10u);
    EXPECT_EQ(sell_o.side,        hft::Side::Sell);
    EXPECT_EQ(sell_o.tif,         hft::TimeInForce::Ioc);
    EXPECT_EQ(sell_o.venue_id,    hft::VenueId{1});
    EXPECT_EQ(sell_o.limit_price, 1010);
    EXPECT_EQ(sell_o.qty,         10u);
}

TEST(CrossVenueStrategy, FiresReverseDirection_BuysOtherLaggingVenue) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ",  999, 1000);
    warmup(h, 2, "ARB     ", 1010, 1011);
    size_t before = h.sor.routed.size();
    h.feed(make_book(1, "ARB     ", 999, 1000)); // persist 1
    h.feed(make_book(1, "ARB     ", 999, 1000)); // persist 2 -> fire
    ASSERT_GT(h.sor.routed.size(), before) << "reverse dislocation did not route";
    ASSERT_EQ(h.sor.routed.size(), before + 2);
    const auto& buy_o  = h.sor.routed[before];
    const auto& sell_o = h.sor.routed[before + 1];
    EXPECT_EQ(buy_o.venue_id,     hft::VenueId{1});
    EXPECT_EQ(buy_o.limit_price,  1000);
    EXPECT_EQ(sell_o.venue_id,    hft::VenueId{2});
    EXPECT_EQ(sell_o.limit_price, 1010);
}

// ---------------------------------------------------------------------------
// Veto gates
// ---------------------------------------------------------------------------

TEST(CrossVenueStrategy, NoFireBeforePersistMin) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1010, 1011);
    warmup(h, 2, "ARB     ",  999, 1000);
    size_t before = h.sor.routed.size();
    h.feed(make_book(1, "ARB     ", 1010, 1011)); // only 1 tick
    EXPECT_EQ(h.sor.routed.size(), before) << "must not fire before persist threshold";
}

TEST(CrossVenueStrategy, NoFireWhenSizeBelowMin) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1010, 1011);
    warmup(h, 2, "ARB     ",  999, 1000);
    size_t before = h.sor.routed.size();
    for (int i = 0; i < 3; ++i)
        h.feed(make_book(1, "ARB     ", 1010, 1011, 3, 3)); // size < SIZE_MIN=5
    EXPECT_EQ(h.sor.routed.size(), before) << "thin size should veto";
}

TEST(CrossVenueStrategy, NoFireWhenOtherVenueInactive) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1010, 1011);
    h.feed(make_book(2, "ARB     ", 999, 1000)); // only 1 v2 quote -> inactive
    size_t before = h.sor.routed.size();
    for (int i = 0; i < 3; ++i)
        h.feed(make_book(1, "ARB     ", 1010, 1011));
    EXPECT_EQ(h.sor.routed.size(), before) << "inactive counter-venue must veto";
}

TEST(CrossVenueStrategy, NoFireOnNormalOverlappingBooks) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1000, 1001);
    warmup(h, 2, "ARB     ", 1000, 1001);
    size_t before = h.sor.routed.size();
    for (int i = 0; i < 10; ++i)
        h.feed(make_book(1, "ARB     ", 1000, 1001));
    EXPECT_EQ(h.sor.routed.size(), before) << "aligned books must never fire";
}

// ---------------------------------------------------------------------------
// In-position latch and re-arm
// ---------------------------------------------------------------------------

TEST(CrossVenueStrategy, NoDuplicateOrdersWhileInPosition) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1010, 1011);
    warmup(h, 2, "ARB     ",  999, 1000);
    size_t before = h.sor.routed.size();
    for (int i = 0; i < 20; ++i)
        h.feed(make_book(1, "ARB     ", 1010, 1011));
    size_t fired = h.sor.routed.size() - before;
    EXPECT_EQ(fired, 2u) << "should fire exactly 2 orders while in position, got " << fired;
}

TEST(CrossVenueStrategy, ReArmsAfterDislocationCloses) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1010, 1011);
    warmup(h, 2, "ARB     ",  999, 1000);
    size_t before = h.sor.routed.size();
    h.feed(make_book(1, "ARB     ", 1010, 1011));
    h.feed(make_book(1, "ARB     ", 1010, 1011)); // fire #1
    size_t after_first = h.sor.routed.size();
    EXPECT_GT(after_first, before) << "first dislocation should fire";
    // Normalize
    h.feed(make_book(2, "ARB     ", 1010, 1011));
    h.feed(make_book(1, "ARB     ", 1010, 1011));
    // Dislocate again
    h.feed(make_book(2, "ARB     ", 999, 1000));
    h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 1
    h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 2 -> fire #2
    EXPECT_GT(h.sor.routed.size(), after_first) << "should re-arm and fire again";
}

// ---------------------------------------------------------------------------
// Previously-known bugs, now fixed
// ---------------------------------------------------------------------------

TEST(CrossVenueStrategy, DifferentSymbolIdsAcrossVenues) {
    Harness<2> h;
    // v1: ARB -> sid 0; v2: ARB -> sid 1 (different dense ids per venue)
    h.venues[0].map_symbol("ARB     ", 0);
    h.venues[1].map_symbol("ARB     ", 1);
    warmup(h, 1, "ARB     ", 1010, 1011);
    warmup(h, 2, "ARB     ",  999, 1000);
    size_t before = h.sor.routed.size();
    for (int i = 0; i < 6; ++i)
        h.feed(make_book(1, "ARB     ", 1010, 1011));
    size_t fired = h.sor.routed.size() - before;
    EXPECT_GE(fired, 2u)
        << "should detect arb even when venues use different sids; fired=" << fired;
}

TEST(CrossVenueStrategy, ThreeVenuesPersistGateStillHolds) {
    Harness<3> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1010, 1011);
    warmup(h, 2, "ARB     ",  999, 1000);
    warmup(h, 3, "ARB     ",  998,  999);
    size_t before = h.sor.routed.size();
    h.feed(make_book(1, "ARB     ", 1010, 1011)); // single update
    size_t fired = h.sor.routed.size() - before;
    EXPECT_EQ(fired, 0u)
        << "persist gate must hold even with 3 venues; fired=" << fired;
}

TEST(CrossVenueStrategy, NoFireAgainstStaleCounterQuote) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1000, 1001);
    warmup(h, 2, "ARB     ",  999, 1000); // last v2 quote
    // Let v2 go silent, advance time past freshness window (1 ms)
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    size_t before = h.sor.routed.size();
    h.feed(make_book(1, "ARB     ", 1010, 1011));
    h.feed(make_book(1, "ARB     ", 1010, 1011));
    size_t fired = h.sor.routed.size() - before;
    EXPECT_EQ(fired, 0u)
        << "must not trade against counter-quote older than freshness window; fired=" << fired;
}

// ---------------------------------------------------------------------------
// Micro-benchmark (informational — always passes)
// ---------------------------------------------------------------------------

TEST(CrossVenueStrategy, PerUpdateLatencyBenchmark) {
    Harness<2> h;
    h.map_all("ARB     ", 0);
    warmup(h, 1, "ARB     ", 1000, 1001);
    warmup(h, 2, "ARB     ", 1000, 1001);
    constexpr int N = 200000;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < N; ++i)
        h.feed(make_book(1, "ARB     ", 1000, 1001));
    auto t1 = std::chrono::steady_clock::now();
    double ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
    std::cout << "[METRIC] " << (ns / N) << " ns/update over " << N << " no-signal updates\n";
    SUCCEED();
}
