#include <gtest/gtest.h>

#include "../../trading_firm/strategy/strategies/MeanReversion.hpp"
#include "../../trading_firm/strategy/StrategyEngine.hpp"
#include "hft/interfaces/feed_handler.hpp"
#include "hft/symbol.hpp"
#include "hft/timestamp.hpp"
#include "hft/values.hpp"

#include <vector>

using namespace trading::strategy;

namespace {

// Minimal IVenueState so SEContext::lookup_symbol doesn't crash.
// Only venue_id() and lookup_symbol() are exercised by SE/MeanReversion.
struct MockVenueState : public hft::IVenueState {
    hft::SymbolTable symtab;
    hft::VenueId     id_;

    explicit MockVenueState(hft::VenueId id) : id_(id) {}

    hft::VenueId  venue_id()  const noexcept override { return id_; }
    bool          is_stale()  const noexcept override { return false; }
    hft::SymbolId lookup_symbol(const hft::Symbol& s) const noexcept override {
        return symtab.lookup(s);
    }
    hft::BookUpdate build_update(const hft::Symbol&, uint64_t,
                                 const hft::ExecutionFill&) const override { return {}; }
    hft::DepthEntry depth_at(const hft::Symbol&, hft::Side, int) const override { return {}; }
    bool           add_order(const hft::Symbol&, hft::Side,
                             hft::OrderId, hft::Price, hft::Quantity) override { return false; }
    hft::ExecutionFill execute_order(hft::OrderId, hft::Quantity) override { return {}; }
    bool           cancel_order(hft::OrderId) override { return false; }
    void           set_stale(bool) override {}
};

struct RecordingSor : public hft::ISmartOrderRouter {
    std::vector<hft::ParentOrder> routed;
    void route_order(const hft::ParentOrder& p,
                     hft::FixedVector<hft::ChildOrder, 16>& out) override {
        routed.push_back(p);
        hft::ChildOrder c{};
        c.child_id  = 1;
        c.symbol    = p.symbol;
        c.side      = p.side;
        c.price     = p.limit_price;
        c.quantity  = p.qty;
        c.venue_id  = p.venue_id;
        out.push_back(c);
    }
    void route_order(const hft::CancelOrder&, hft::FixedVector<hft::CancelOrder, 16>&) override {}
    std::optional<hft::ChildOrder> lookup_and_claim(hft::OrderReferenceNumber) override { return std::nullopt; }
    std::optional<hft::OrderReferenceNumber> get_orn_for_token(const hft::OrderToken&) override { return std::nullopt; }
};

// Builds a BookUpdate with recv_ns stamped now (required for isFresh).
hft::BookUpdate make_update(hft::VenueId vid, hft::Symbol sym,
                             hft::Price bid, hft::Price ask,
                             hft::Quantity trade_qty = 0,
                             hft::Side aggressor = hft::Side::Buy) {
    hft::BookUpdate u{};
    u.venue_id       = vid;
    u.symbol         = sym;
    u.bid_price      = bid;
    u.ask_price      = ask;
    u.bid_size       = 10;
    u.ask_size       = 10;
    u.last_trade_qty = trade_qty;
    u.aggressor_side = aggressor;
    u.recv_ns        = hft::now();
    return u;
}

// Helper: build a StrategyEngine + MeanReversionStrategy wired together.
// Caller owns all objects; returns raw ptrs for feeding updates.
struct Fixture {
    MockVenueState    vs;
    RecordingSor      sor;
    StrategyEngine    se;
    MeanReversionStrategy strat;

    explicit Fixture(hft::VenueId vid = 0)
        : vs(vid), sor(), se(sor), strat(se.ctx())
    {
        const hft::IVenueState* arr[] = {&vs};
        se.init_from(std::span<const hft::IVenueState*>{arr, 1});
        se.add_strategy(&strat);
    }

    void feed(const hft::BookUpdate& u) { se.on_book_update(u); }
};

// Warm up the context until roll_slow is full AND venue is active.
// Returns the sym used.
hft::Symbol warmup(Fixture& fx, hft::VenueId vid,
                   hft::Price flat_bid, hft::Price flat_ask,
                   int extra = 0) {
    hft::Symbol sym = hft::make_symbol("REV     ");
    fx.vs.symtab.intern(sym);  // must be interned before any lookup

    const int needed = SEContext::WINDOW_SLOW + SEContext::ACTIVE_CNT_THRESHOLD + extra;
    for (int i = 0; i < needed; ++i)
        fx.feed(make_update(vid, sym, flat_bid, flat_ask));
    return sym;
}

}  // namespace

// ── Diagnostic ───────────────────────────────────────────────────────────────

TEST(MeanReversionStrategy, DebugContextAfterWarmup) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    const auto& ctx = fx.se.ctx();
    const hft::SymbolId sid = fx.vs.symtab.lookup(sym);
    ASSERT_NE(sid, hft::INVALID_SYMBOL_ID) << "symbol not interned in mock";

    const uint32_t idx = hft::book_index(0, static_cast<uint16_t>(sid));
    EXPECT_TRUE(ctx.isActive(0))         << "venue not active after warmup";
    EXPECT_TRUE(ctx.roll_slow[idx].full()) << "roll_slow not full after warmup";
    EXPECT_GT(ctx.mid(idx), hft::Price{0}) << "mid should be non-zero";

    // feed spike and inspect diff vs threshold
    fx.feed(make_update(0, sym, bid + 20, ask + 20));
    const hft::Price m    = ctx.mid(idx);
    const hft::Price mean = ctx.slow_ma(idx);
    const hft::Price diff = m - mean;
    const hft::Price thr  = std::max(hft::Price{MeanReversionStrategy::TICKS_THRESHOLD},
                                     hft::Price{MeanReversionStrategy::STDDEV_MULT * ctx.baseline_stddev[idx]});
    EXPECT_GT(std::abs(diff), thr)
        << "diff=" << diff << " thr=" << thr << " m=" << m << " mean=" << mean;
}

// ── Basic signal tests ────────────────────────────────────────────────────────

TEST(MeanReversionStrategy, FiresSellOnSpikeUp) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    // spike up by 30 double-ticks (well above TICKS_THRESHOLD=16)
    fx.feed(make_update(0, sym, bid + 20, ask + 20));

    ASSERT_FALSE(fx.sor.routed.empty()) << "upward spike should trigger sell";
    EXPECT_EQ(fx.sor.routed.front().side, hft::Side::Sell);
}

TEST(MeanReversionStrategy, FiresBuyOnSpikeDown) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    fx.feed(make_update(0, sym, bid - 20, ask - 20));

    ASSERT_FALSE(fx.sor.routed.empty()) << "downward spike should trigger buy";
    EXPECT_EQ(fx.sor.routed.front().side, hft::Side::Buy);
}

// ── Qty floor test ────────────────────────────────────────────────────────────

TEST(MeanReversionStrategy, OrderQtyAtLeastBaseQty) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    // spike with zero flow → sizedQty should floor at BASE_QTY, not 0
    fx.feed(make_update(0, sym, bid + 20, ask + 20, /*trade_qty=*/0));

    ASSERT_FALSE(fx.sor.routed.empty());
    EXPECT_GE(fx.sor.routed.front().qty, MeanReversionStrategy::BASE_QTY);
}

// ── Gate tests ────────────────────────────────────────────────────────────────

TEST(MeanReversionStrategy, NoSignalDuringWarmup) {
    Fixture fx;
    hft::Symbol sym = hft::make_symbol("REV     ");
    fx.vs.symtab.intern(sym);

    // only 3 updates — far below WINDOW_SLOW
    for (int i = 0; i < 3; ++i)
        fx.feed(make_update(0, sym, 10'000 + i * 30, 10'100 + i * 30));

    EXPECT_TRUE(fx.sor.routed.empty()) << "must not fire before window is full";
}

TEST(MeanReversionStrategy, NoSignalBelowThreshold) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    // tiny move (1 double-tick) — below TICKS_THRESHOLD
    fx.feed(make_update(0, sym, bid + 1, ask + 1));

    EXPECT_TRUE(fx.sor.routed.empty()) << "sub-threshold deviation must not fire";
}

TEST(MeanReversionStrategy, NoSignalWhenGapFlagged) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    hft::BookUpdate u = make_update(0, sym, bid + 20, ask + 20);
    u.has_gap = true;
    fx.feed(u);

    EXPECT_TRUE(fx.sor.routed.empty()) << "stale/gap book must be skipped";
}

// ── Flow veto (decoy defeat) ──────────────────────────────────────────────────

TEST(MeanReversionStrategy, VetoedWhenFlowConfirmsMove) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    // fill flow_buf with buy aggression matching upward price move
    for (int i = 0; i < SEContext::WINDOW_SLOW; ++i)
        fx.feed(make_update(0, sym, bid + i, ask + i,
                            /*trade_qty=*/200, hft::Side::Buy));

    // large spike up backed by buy flow → should be vetoed (momentum, not reversion)
    fx.feed(make_update(0, sym, bid + 100, ask + 100,
                        /*trade_qty=*/200, hft::Side::Buy));

    EXPECT_TRUE(fx.sor.routed.empty())
        << "sustained buy flow confirming upward move should veto mean-reversion sell";
}

// ── Position guard ────────────────────────────────────────────────────────────

TEST(MeanReversionStrategy, InPositionPreventsDoubleEntry) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    fx.feed(make_update(0, sym, bid + 20, ask + 20));  // first spike — fires
    const std::size_t after_first = fx.sor.routed.size();

    fx.feed(make_update(0, sym, bid + 20, ask + 20));  // second spike — blocked
    EXPECT_EQ(fx.sor.routed.size(), after_first)
        << "in_position_ guard must prevent a second entry";
}

// ── Position limit guard ──────────────────────────────────────────────────────

TEST(MeanReversionStrategy, SellBlockedAtMaxShort) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    // Simulate net position at MAX_SHORT (already maximally short).
    const_cast<SEContext&>(fx.se.ctx()).net_position_[sym] = MeanReversionStrategy::MAX_SHORT;

    // spike up → would normally sell, but position is at max short
    fx.feed(make_update(0, sym, bid + 20, ask + 20));
    EXPECT_TRUE(fx.sor.routed.empty())
        << "sell must be blocked when position is already at MAX_SHORT";
}

TEST(MeanReversionStrategy, BuyBlockedAtMaxLong) {
    Fixture fx;
    const hft::Price bid = 10'000, ask = 10'100;
    hft::Symbol sym = warmup(fx, 0, bid, ask);

    const_cast<SEContext&>(fx.se.ctx()).net_position_[sym] = MeanReversionStrategy::MAX_LONG;

    // spike down → would normally buy, but position is at max long
    fx.feed(make_update(0, sym, bid - 20, ask - 20));
    EXPECT_TRUE(fx.sor.routed.empty())
        << "buy must be blocked when position is already at MAX_LONG";
}
