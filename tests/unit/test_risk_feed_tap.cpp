// Tests for RiskFeedTap — the market-data tap that feeds the latest reference
// price into the Risk Gateway. Test code is AI-allowed (plumbing, not graded).
//
// What we verify:
//   1. The tap forwards every BookUpdate to the downstream sink unchanged.
//   2. A fresh (non-stale) update sets Risk's reference price, which arms the
//      price collar (out-of-band orders get rejected, in-band accepted).
//   3. A stale update (has_gap) does NOT set the reference price.
//   4. A zero/empty book (mid == 0) does NOT set the reference price.

#include <gtest/gtest.h>

#include "../../trading_firm/risk_gateway/RiskFeedTap.hpp"

#include "hft/endian.hpp"
#include "hft/event.hpp"
#include "hft/ouch_42.hpp"

#include <cstring>
#include <span>
#include <vector>

using trading::risk::RiskFeedTap;
using trading::risk::RiskGateway;

namespace {

// Downstream sink that records everything it receives.
struct RecordingSink : public hft::IMarketDataSink {
    std::vector<hft::BookUpdate> seen;
    void on_book_update(const hft::BookUpdate& u) override { seen.push_back(u); }
};

hft::BookUpdate make_update(hft::Price bid, hft::Price ask, bool stale = false) {
    hft::BookUpdate u{};
    std::memcpy(u.symbol.data(), "ABC     ", 8);
    u.bid_price = bid;
    u.bid_size  = 10;
    u.ask_price = ask;
    u.ask_size  = 10;
    u.venue_id  = 0;
    u.has_gap   = stale;
    return u;
}

// Build the minimal EnterOrderMessage the collar check reads (shares + price,
// both big-endian on the wire).
hft::protocol::ouch42::EnterOrderMessage make_order(uint32_t shares, uint32_t price) {
    hft::protocol::ouch42::EnterOrderMessage msg{};
    msg.message_type = 'O';
    msg.shares = hft::common::swap32(shares);
    msg.price  = hft::common::swap32(price);
    return msg;
}

// max_shares = 1000, collar = 500 bps (5%), rate limit high enough to ignore.
RiskGateway make_risk() { return RiskGateway{1000, 500, 1'000'000}; }

}  // namespace

TEST(RiskFeedTap, ForwardsUpdatesToDownstream) {
    RecordingSink sink;
    RiskGateway   risk = make_risk();
    RiskGateway*  risk_arr[] = {&risk};
    RiskFeedTap   tap{sink, std::span<RiskGateway* const>{risk_arr}};

    tap.on_book_update(make_update(1'000'000, 1'000'200));
    tap.on_book_update(make_update(1'000'100, 1'000'300));

    ASSERT_EQ(sink.seen.size(), 2u);
    EXPECT_EQ(sink.seen[0].bid_price, 1'000'000);
    EXPECT_EQ(sink.seen[1].ask_price, 1'000'300);
}

TEST(RiskFeedTap, FreshUpdateArmsTheCollar) {
    RecordingSink sink;
    RiskGateway   risk = make_risk();
    RiskGateway*  risk_arr[] = {&risk};
    RiskFeedTap   tap{sink, std::span<RiskGateway* const>{risk_arr}};

    // mid = (1'000'000 + 1'000'200) / 2 = 1'000'100; band = 5% = 50'005.
    tap.on_book_update(make_update(1'000'000, 1'000'200));

    char reason[32] = {};

    // In-band order at the mid -> accepted.
    auto in_band = make_order(/*shares=*/10, /*price=*/1'000'100);
    EXPECT_TRUE(risk.validate_order(in_band, reason));

    // Way out of band -> rejected by the collar.
    auto out_band = make_order(/*shares=*/10, /*price=*/2'000'000);
    EXPECT_FALSE(risk.validate_order(out_band, reason));
    EXPECT_STREQ(reason, "ERR_PRICE");
}

TEST(RiskFeedTap, StaleUpdateDoesNotSetReference) {
    RecordingSink sink;
    RiskGateway   risk = make_risk();
    RiskGateway*  risk_arr[] = {&risk};
    RiskFeedTap   tap{sink, std::span<RiskGateway* const>{risk_arr}};

    // Stale book: tap must NOT update the reference price.
    tap.on_book_update(make_update(1'000'000, 1'000'200, /*stale=*/true));

    // reference stays 0 -> collar is skipped -> even a wild price passes.
    char reason[32] = {};
    auto wild = make_order(/*shares=*/10, /*price=*/2'000'000);
    EXPECT_TRUE(risk.validate_order(wild, reason));

    // But the update is still forwarded downstream.
    EXPECT_EQ(sink.seen.size(), 1u);
}

TEST(RiskFeedTap, ZeroMidDoesNotSetReference) {
    RecordingSink sink;
    RiskGateway   risk = make_risk();
    RiskGateway*  risk_arr[] = {&risk};
    RiskFeedTap   tap{sink, std::span<RiskGateway* const>{risk_arr}};

    tap.on_book_update(make_update(0, 0));  // empty book, mid == 0

    char reason[32] = {};
    auto wild = make_order(/*shares=*/10, /*price=*/2'000'000);
    EXPECT_TRUE(risk.validate_order(wild, reason));  // collar still disarmed
}

// The point of per-venue risk: a venue-0 update must arm only venue 0's collar,
// leaving venue 1's gateway untouched.
TEST(RiskFeedTap, RoutesReferencePricePerVenue) {
    RecordingSink sink;
    RiskGateway   r0 = make_risk();
    RiskGateway   r1 = make_risk();
    RiskGateway*  risk_arr[] = {&r0, &r1};
    RiskFeedTap   tap{sink, std::span<RiskGateway* const>{risk_arr}};

    // make_update() stamps venue_id 0, so only r0 should get a reference price.
    tap.on_book_update(make_update(1'000'000, 1'000'200));

    char reason[32] = {};
    auto out_band = make_order(/*shares=*/10, /*price=*/2'000'000);
    EXPECT_FALSE(r0.validate_order(out_band, reason));  // venue 0 collar armed -> reject
    EXPECT_TRUE(r1.validate_order(out_band, reason));   // venue 1 untouched -> passes
}
