// In-process integration test for the sharded sequencer pipeline:
//   ingress rings -> sequencer thread -> partition rings -> K worker threads
//   -> OUCH rings  (drained here, standing in for the Exit Gateway)
//   -> ITCH rings  (drained here, standing in for the Publisher)
// No sockets — exercises the real sequencer_loop / worker_loop / engines.

#include <gtest/gtest.h>
#include "sequencer/Sequencer.hpp"
#include "hft/exchange_queue.hpp"
#include "hft/endian.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

using namespace exchange::sequencer;
using hft::common::swap32;
using Clock = std::chrono::steady_clock;

static hft::WorkItem make_enter(hft::ConnId conn, char side, uint32_t shares,
                                uint32_t price, const char* sym8) {
    static std::atomic<int> tok{0};
    hft::WorkItem w;
    w.conn_id = conn;
    w.kind = 'O';
    std::memcpy(w.route_stock, sym8, 8);
    w.enter.message_type = 'O';
    w.enter.buy_sell_indicator = side;
    w.enter.shares = swap32(shares);
    w.enter.price  = swap32(price);
    std::memcpy(w.enter.stock, sym8, 8);
    std::snprintf(w.enter.user_order_token, 14, "TOK%010d", tok.fetch_add(1));
    return w;
}

// Drain all rings in an array into `out` for a fixed time budget.
template <class Ring, std::size_t N, class Item>
static void drain_for(std::array<Ring, N>& rings, std::vector<Item>& out,
                      std::chrono::milliseconds budget) {
    auto deadline = Clock::now() + budget;
    Item it;
    while (Clock::now() < deadline) {
        bool any = false;
        for (auto& r : rings) while (r.try_pop(it)) { out.push_back(it); any = true; }
        if (!any) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

TEST(ExchangePipeline, CrossRoutesBothLegsAndFeedsItch) {
    std::vector<std::string> syms = {"AAPL", "MSFT", "GOOG", "NVDA"};

    auto engines = build_engines(syms);
    // heap-allocate the rings (large + non-movable)
    auto ingress   = std::make_unique<std::array<hft::IngressRing,   4>>();
    auto partition = std::make_unique<std::array<hft::PartitionRing,  K>>();
    auto ouch      = std::make_unique<std::array<hft::OuchRing,       K>>();
    auto itch      = std::make_unique<std::array<hft::ItchRing,       K>>();

    std::atomic<bool> running{true};
    std::thread seq_t([&]{ sequencer_loop(ingress->data(), ingress->size(), *partition, running); });
    std::vector<std::thread> workers;
    for (std::size_t p = 0; p < K; ++p)
        workers.emplace_back([&, p]{
            worker_loop(*engines[p], (*partition)[p], (*ouch)[p], (*itch)[p], running);
        });

    // conn 1 rests an AAPL ask; conn 2 crosses it.
    (*ingress)[1].try_push(make_enter(1, 'S', 10, 10000, "AAPL    "));
    (*ingress)[2].try_push(make_enter(2, 'B', 10, 10000, "AAPL    "));

    std::vector<hft::ResponseItem> ouch_out;
    std::vector<hft::ItchEvent>    itch_out;
    drain_for(*ouch, ouch_out, std::chrono::milliseconds(300));
    drain_for(*itch, itch_out, std::chrono::milliseconds(50));

    running = false;
    seq_t.join();
    for (auto& t : workers) t.join();

    // --- OUCH assertions ---
    int accepts = 0, taker_to_2 = 0, maker_to_1 = 0;
    for (auto& r : ouch_out) {
        if (std::holds_alternative<Accept>(r.msg)) ++accepts;
        if (std::holds_alternative<Fill>(r.msg)) {
            const Fill& f = std::get<Fill>(r.msg);
            if (f.role == hft::LiquidityRole::Taker && r.conn_id == 2) ++taker_to_2;
            if (f.role == hft::LiquidityRole::Maker && r.conn_id == 1) ++maker_to_1;
        }
    }
    EXPECT_GE(accepts, 2);        // both orders accepted
    EXPECT_GE(taker_to_2, 1);     // taker leg routed to the aggressor (conn 2)
    EXPECT_GE(maker_to_1, 1);     // maker leg routed to the resting owner (conn 1)

    // --- ITCH assertions: exactly one execution per trade on the feed ---
    int execs = 0;
    for (auto& e : itch_out) {
        if (std::holds_alternative<hft::protocol::itch50::OrderExecutedMessage>(e.msg) ||
            std::holds_alternative<hft::protocol::itch50::OrderExecutedWithPriceMessage>(e.msg))
            ++execs;
    }
    EXPECT_EQ(execs, 1);          // 2 OUCH fill legs → ONE public trade
}

TEST(ExchangePipeline, DifferentSymbolsRouteToOwnPartitions) {
    std::vector<std::string> syms = {"AAPL", "MSFT", "GOOG", "NVDA"};
    auto engines = build_engines(syms);
    auto ingress   = std::make_unique<std::array<hft::IngressRing,   2>>();
    auto partition = std::make_unique<std::array<hft::PartitionRing,  K>>();
    auto ouch      = std::make_unique<std::array<hft::OuchRing,       K>>();
    auto itch      = std::make_unique<std::array<hft::ItchRing,       K>>();

    std::atomic<bool> running{true};
    std::thread seq_t([&]{ sequencer_loop(ingress->data(), ingress->size(), *partition, running); });
    std::vector<std::thread> workers;
    for (std::size_t p = 0; p < K; ++p)
        workers.emplace_back([&, p]{
            worker_loop(*engines[p], (*partition)[p], (*ouch)[p], (*itch)[p], running);
        });

    // one order per symbol — every one must be accepted (i.e. routed to the
    // partition whose engine actually holds that symbol).
    (*ingress)[0].try_push(make_enter(1, 'B', 5, 9000, "AAPL    "));
    (*ingress)[0].try_push(make_enter(1, 'B', 5, 9000, "MSFT    "));
    (*ingress)[0].try_push(make_enter(1, 'B', 5, 9000, "GOOG    "));
    (*ingress)[0].try_push(make_enter(1, 'B', 5, 9000, "NVDA    "));

    std::vector<hft::ResponseItem> ouch_out;
    drain_for(*ouch, ouch_out, std::chrono::milliseconds(300));

    running = false;
    seq_t.join();
    for (auto& t : workers) t.join();

    int accepts = 0, rejects = 0;
    for (auto& r : ouch_out) {
        if (std::holds_alternative<Accept>(r.msg)) ++accepts;
        if (std::holds_alternative<Reject>(r.msg)) ++rejects;
    }
    EXPECT_EQ(accepts, 4);        // all four symbols routed to the right engine
    EXPECT_EQ(rejects, 0);        // none mis-routed to an engine that lacks the symbol
}
