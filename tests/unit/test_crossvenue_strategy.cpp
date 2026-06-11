// Standalone verification harness for CrossVenueStrategy.
//
// Self-contained (no gtest dependency) so it can be compiled directly against
// the real strategy source:
//
//   (see the single-line build command below)
//
// It exercises the strategy through the real StrategyEngine -> SEContext path,
// using mock IVenueState / ISmartOrderRouter implementations.
//
// Build/run command (single line):
//   g++ -std=c++23 -O2 -I common/include tests/unit/test_crossvenue_strategy.cpp
//       trading_firm/strategy/StrategyEngine.cpp
//       trading_firm/strategy/strategies/CrossVenue.cpp -o cv_test
//
// Convention: a green run (0 failures) == healthy strategy. The three
// "KNOWN ISSUE" probes assert the CORRECT behaviour, so they FAIL against the
// current implementation -- each failure is a confirmed defect.

#include "../../trading_firm/strategy/strategies/CrossVenue.hpp"
#include "../../trading_firm/strategy/StrategyEngine.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/feed_handler.hpp"
#include "hft/timestamp.hpp"

#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace trading::strategy;

// ---------------------------------------------------------------------------
// Minimal test framework
// ---------------------------------------------------------------------------
namespace {
int g_checks = 0, g_failures = 0;
std::string g_current_test;
std::vector<std::string> g_failed_tests;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(cond)) {                                                        \
            ++g_failures;                                                     \
            std::cout << "    [FAIL] " << (msg) << "  (" #cond ")\n";        \
            g_failed_tests.push_back(g_current_test + ": " + (msg));          \
        }                                                                     \
    } while (0)

#define SECTION(name)                                                         \
    g_current_test = name;                                                    \
    std::cout << "\n=== " << name << " ===\n"

// ---------------------------------------------------------------------------
// Mocks
// ---------------------------------------------------------------------------

// Records every routed ParentOrder.
struct RecordingSor : public hft::ISmartOrderRouter {
    std::vector<hft::ParentOrder> routed;
    void route_order(const hft::ParentOrder& parent,
                     hft::FixedVector<hft::ChildOrder, 16>& /*out*/) override {
        routed.push_back(parent);
    }
};

// Venue whose symbol->id mapping is configurable, so we can model venues that
// intern the same symbol to different SymbolIds.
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
    hft::Quantity depth_qty(const hft::Symbol&, hft::Side, int) const override { return 10; }
    hft::Price    depth_price(const hft::Symbol&, hft::Side, int) const override { return 0; }
    bool add_order(const hft::Symbol&, hft::Side, hft::OrderId, hft::Price, hft::Quantity) override { return true; }
    hft::ExecutionFill execute_order(hft::OrderId, hft::Quantity) override { return {}; }
    bool cancel_order(hft::OrderId) override { return true; }
    bool replace_order(hft::OrderId, hft::OrderId, hft::Price, hft::Quantity) override { return true; }
    void set_stale(bool) override {}
};

constexpr int64_t TICK = 100;  // 1 market tick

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
    u.recv_ns = hft::now();   // fresh
    return u;
}

// Feed a venue enough flat fresh quotes that ctx_.isActive(venue) becomes true.
// ACTIVE_CNT_THRESHOLD updates are required.
template <class H>
void warmup(H& h, hft::VenueId v, const char (&sym)[9], int64_t bid, int64_t ask) {
    for (int i = 0; i < SEContext::ACTIVE_CNT_THRESHOLD + 1; ++i)
        h.feed(make_book(v, sym, bid, ask));
}

}  // namespace

// ---------------------------------------------------------------------------
// Harness: StrategyEngine -> SEContext -> CrossVenueStrategy, configurable venues
// ---------------------------------------------------------------------------
template <int NVENUES>
struct Harness {
    std::vector<MockVenue> venues;
    RecordingSor           sor;
    StrategyEngine         se;
    CrossVenueStrategy     cv;

    Harness() : se(sor), cv(se.ctx()) {
        venues.reserve(NVENUES);
        for (int i = 0; i < NVENUES; ++i) venues.emplace_back(hft::VenueId(i + 1));
        // default: all venues map "ARB     " (and others) to sid 0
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

// ===========================================================================
int main() {
    std::cout << "CrossVenueStrategy verification harness\n";
    std::cout << "PERSIST_MIN=2  SIZE_MIN=5  ACTIVE_CNT_THRESHOLD="
              << SEContext::ACTIVE_CNT_THRESHOLD << "\n";

    // -- 1. Happy path: venue1 bid > venue2 ask, persists -> buy lagging v2 ---
    {
        SECTION("FiresOnSustainedDislocation_BuysLaggingVenue");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        // v1 rich book: bid 1010 / ask 1011 ; v2 lagging: bid 999 / ask 1000.
        // v1.bid(1010) > v2.ask(1000) -> v2 is cheap, buy v2 @ 1000.
        warmup(h, 1, "ARB     ", 1010, 1011);
        warmup(h, 2, "ARB     ",  999, 1000);
        size_t before = h.sor.routed.size();
        // Now drive crossed quotes that persist. Each v1 update sees stale v2.
        h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 1
        h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 2 -> fire
        CHECK(h.sor.routed.size() > before, "an order should be routed after persist");
        if (h.sor.routed.size() == before + 2) {
            const auto& buy_o = h.sor.routed[before];
            const auto& sell_o = h.sor.routed[before + 1];
            
            CHECK(buy_o.side == hft::Side::Buy, "side should be Buy");
            CHECK(buy_o.tif == hft::TimeInForce::Ioc, "tif should be IOC");
            CHECK(buy_o.venue_id == 2, "should buy the lagging venue (v2)");
            CHECK(buy_o.limit_price == 1000, "limit should be lagging venue ask (1000)");
            CHECK(buy_o.qty == 10, "qty should match available liquidity");

            CHECK(sell_o.side == hft::Side::Sell, "side should be Sell");
            CHECK(sell_o.tif == hft::TimeInForce::Ioc, "tif should be IOC");
            CHECK(sell_o.venue_id == 1, "should sell the leading venue (v1)");
            CHECK(sell_o.limit_price == 1010, "limit should be leading venue bid (1010)");
            CHECK(sell_o.qty == 10, "qty should match available liquidity");
        } else {
            CHECK(false, "Should have routed exactly 2 orders (buy and sell)");
        }
    }

    // -- 2. Reverse direction: venue2 bid > venue1 ask -> buy lagging v1 ------
    {
        SECTION("FiresReverseDirection_BuysOtherLaggingVenue");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        warmup(h, 1, "ARB     ",  999, 1000);   // v1 cheap/lagging
        warmup(h, 2, "ARB     ", 1010, 1011);   // v2 rich
        size_t before = h.sor.routed.size();
        // v2.bid(1010) > v1.ask(1000). Drive v1 updates so its loop sees v2.
        h.feed(make_book(1, "ARB     ", 999, 1000)); // persist 1
        h.feed(make_book(1, "ARB     ", 999, 1000)); // persist 2 -> fire
        CHECK(h.sor.routed.size() > before, "reverse dislocation should route");
        if (h.sor.routed.size() == before + 2) {
            const auto& buy_o = h.sor.routed[before];
            const auto& sell_o = h.sor.routed[before + 1];
            CHECK(buy_o.venue_id == 1, "should buy lagging venue v1");
            CHECK(buy_o.limit_price == 1000, "limit should be v1 ask (1000)");
            CHECK(sell_o.venue_id == 2, "should sell leading venue v2");
            CHECK(sell_o.limit_price == 1010, "limit should be v2 bid (1010)");
        }
    }

    // -- 3. Persistence gate: a single crossed update must NOT fire ----------
    {
        SECTION("NoFireBeforePersistMin");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        warmup(h, 1, "ARB     ", 1010, 1011);
        warmup(h, 2, "ARB     ",  999, 1000);
        size_t before = h.sor.routed.size();
        h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 1 only
        CHECK(h.sor.routed.size() == before, "must not fire on first crossed tick");
    }

    // -- 4. Size gate: crossed but thin book must NOT fire -------------------
    {
        SECTION("NoFireWhenSizeBelowMin");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        warmup(h, 1, "ARB     ", 1010, 1011);
        // v2 lagging but only 3 lots on the ask (< SIZE_MIN=5).
        warmup(h, 2, "ARB     ",  999, 1000);
        size_t before = h.sor.routed.size();
        h.feed(make_book(1, "ARB     ", 1010, 1011, /*bid_sz*/3, /*ask_sz*/3));
        h.feed(make_book(1, "ARB     ", 1010, 1011, 3, 3));
        h.feed(make_book(1, "ARB     ", 1010, 1011, 3, 3));
        CHECK(h.sor.routed.size() == before, "thin near-side size must veto");
    }

    // -- 5. Inactive other venue must NOT fire -------------------------------
    {
        SECTION("NoFireWhenOtherVenueInactive");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        warmup(h, 1, "ARB     ", 1010, 1011);
        // v2 gets only ONE quote -> active_count(2)=1 < threshold -> inactive.
        h.feed(make_book(2, "ARB     ", 999, 1000));
        size_t before = h.sor.routed.size();
        h.feed(make_book(1, "ARB     ", 1010, 1011));
        h.feed(make_book(1, "ARB     ", 1010, 1011));
        h.feed(make_book(1, "ARB     ", 1010, 1011));
        CHECK(h.sor.routed.size() == before, "inactive counter-venue must veto");
    }

    // -- 6. Normal (non-crossed) books must NOT fire -------------------------
    {
        SECTION("NoFireOnNormalOverlappingBooks");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        warmup(h, 1, "ARB     ", 1000, 1001);
        warmup(h, 2, "ARB     ", 1000, 1001);
        size_t before = h.sor.routed.size();
        for (int i = 0; i < 10; ++i)
            h.feed(make_book(1, "ARB     ", 1000, 1001));
        CHECK(h.sor.routed.size() == before, "aligned books must never fire");
    }

    // -- 7. In-position latch: sustained dislocation fires ONCE --------------
    {
        SECTION("NoDuplicateOrdersWhileInPosition");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        warmup(h, 1, "ARB     ", 1010, 1011);
        warmup(h, 2, "ARB     ",  999, 1000);
        size_t before = h.sor.routed.size();
        for (int i = 0; i < 20; ++i)
            h.feed(make_book(1, "ARB     ", 1010, 1011));
        size_t fired = h.sor.routed.size() - before;
        CHECK(fired == 2, "should fire exactly two orders while in position (got "
                          + std::to_string(fired) + ")");
    }

    // -- 8. Re-arm: fire, books normalize, dislocate again -> fire again -----
    {
        SECTION("ReArmsAfterDislocationCloses");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        warmup(h, 1, "ARB     ", 1010, 1011);
        warmup(h, 2, "ARB     ",  999, 1000);
        size_t before = h.sor.routed.size();
        h.feed(make_book(1, "ARB     ", 1010, 1011));
        h.feed(make_book(1, "ARB     ", 1010, 1011)); // fire #1
        size_t after_first = h.sor.routed.size();
        // Normalize: v2 catches up so books align (no cross). This should reset in_pos.
        h.feed(make_book(2, "ARB     ", 1010, 1011));
        h.feed(make_book(1, "ARB     ", 1010, 1011)); // neither cross -> reset in_pos
        // Dislocate again: v2 falls back.
        h.feed(make_book(2, "ARB     ", 999, 1000));
        h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 1
        h.feed(make_book(1, "ARB     ", 1010, 1011)); // persist 2 -> fire #2
        CHECK(after_first > before, "first dislocation should fire");
        CHECK(h.sor.routed.size() > after_first, "should re-arm and fire again");
    }

    // -- 9. KNOWN ISSUE: venues interning the same symbol to different SymbolIds.
    //       The strategy indexes the other venue's slot using the CURRENT
    //       venue's sid. If they differ, it reads the wrong/empty slot.
    //       Correct behaviour: it SHOULD still detect the cross-venue arb.
    {
        SECTION("KNOWN_ISSUE_DifferentSymbolIdsAcrossVenues");
        Harness<2> h;
        // v1 maps ARB -> 0, v2 maps ARB -> 1 (legal per IVenueState contract:
        // sids are only guaranteed consistent within a venue).
        h.venues[0].map_symbol("ARB     ", 0);
        h.venues[1].map_symbol("ARB     ", 1);
        warmup(h, 1, "ARB     ", 1010, 1011);
        warmup(h, 2, "ARB     ",  999, 1000);
        size_t before = h.sor.routed.size();
        for (int i = 0; i < 6; ++i)
            h.feed(make_book(1, "ARB     ", 1010, 1011));
        size_t fired = h.sor.routed.size() - before;
        // Document observed behaviour. A correct cross-venue strategy SHOULD
        // still detect the arb here (same wire symbol on both venues).
        std::cout << "    [INFO] orders fired with mismatched sids: " << fired << "\n";
        CHECK(fired >= 2,
              "should detect arb even when venues use different sids (blind today)");
    }

    // -- 10. KNOWN ISSUE: shared per-idx state across 3 venues bypasses persist.
    //        With 3 active venues, one update's inner loop touches the SAME
    //        st_[idx] twice; two simultaneous dislocations can push
    //        persist_count to 2 within a SINGLE update -> immediate fire.
    //        Correct behaviour: the persist gate should still require 2 ticks.
    {
        SECTION("KNOWN_ISSUE_ThreeVenuesBypassPersistGate");
        Harness<3> h;
        h.map_all("ARB     ", 0);
        // v1 rich; v2 and v3 both lagging (cheap) at the same time.
        warmup(h, 1, "ARB     ", 1010, 1011);
        warmup(h, 2, "ARB     ",  999, 1000);
        warmup(h, 3, "ARB     ",  998,  999);
        size_t before = h.sor.routed.size();
        // A SINGLE v1 update: loop hits v2 (persist->1) then v3 (persist->2)->fire.
        h.feed(make_book(1, "ARB     ", 1010, 1011));
        size_t fired = h.sor.routed.size() - before;
        std::cout << "    [INFO] orders fired on the FIRST update (3 venues): "
                  << fired << "\n";
        CHECK(fired == 0,
              "OBSERVED: persist gate bypassed on first tick with 3 venues");
    }

    // -- 11. KNOWN ISSUE: no freshness re-check on the resting counter-quote.
    //        Warm v2, then let it go silent. Keep updating v1 until it crosses
    //        the STALE v2 quote. isActive(v2) never decays without updates, so
    //        the strategy fires against a quote that may be arbitrarily old.
    //        Correct behaviour: a quote older than the freshness window should
    //        NOT be tradeable.
    {
        SECTION("KNOWN_ISSUE_FiresAgainstStaleCounterQuote");
        Harness<2> h;
        h.map_all("ARB     ", 0);
        warmup(h, 1, "ARB     ", 1000, 1001);
        warmup(h, 2, "ARB     ",  999, 1000);   // last v2 quote: ask 1000
        // v2 now goes silent. Simulate the passage of time then move v1 up so
        // v1.bid (1010) > stale v2.ask (1000).
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        size_t before = h.sor.routed.size();
        h.feed(make_book(1, "ARB     ", 1010, 1011));
        h.feed(make_book(1, "ARB     ", 1010, 1011));
        size_t fired = h.sor.routed.size() - before;
        std::cout << "    [INFO] orders fired against a stale counter-quote: "
                  << fired << "\n";
        CHECK(fired == 0,
              "should not trade against a counter-quote older than the freshness window");
    }

    // -- Micro-benchmark: per-update latency (informational) -----------------
    {
        SECTION("Metric_PerUpdateLatency");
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
        std::cout << "    [METRIC] " << (ns / N) << " ns/update over " << N
                  << " no-signal updates\n";
        CHECK(true, "benchmark ran");
    }

    // -- Summary --------------------------------------------------------------
    std::cout << "\n========================================\n";
    std::cout << "Checks: " << g_checks << "   Failures: " << g_failures << "\n";
    if (g_failures) {
        std::cout << "Failed checks:\n";
        for (auto& f : g_failed_tests) std::cout << "  - " << f << "\n";
    }
    std::cout << "========================================\n";
    return g_failures == 0 ? 0 : 1;
}
