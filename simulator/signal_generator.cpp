// signal_generator: programmatically generates ITCH 5.0 market-data streams
// that embed the four trading signal patterns from README §Signal Event Designs.
//
// Unlike scenario_player (which replays a static JSON file), this tool builds
// each signal's mechanics directly in code. Groups 3 & 4 implement the four
// inject_* functions; everything else — VenueStream, baseline book, noise
// ticks, CLI parsing — is provided infrastructure.
//
// Usage:
//   signal_generator --signal <imbalance|xvenue|momentum|mean_reversion>
//                    [--decoy] [--ip 127.0.0.1] [--base-port 12345]
//                    [--gap-ms <N>] [--loop]
//
// Wire format: MoldUDP-lite frames over UDP (same as scenario_player and
//              feed_publisher). Venue A = base_port, Venue B = base_port+1.
//
// Groups 3 & 4 own this file. See README §Signal Event Designs for the
// required event timelines, the decoy variants, and the difficulty knobs.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <ranges>

#include "hft/endian.hpp"
#include "hft/itch_50.hpp"
#include "hft/net/udp.hpp"
#include "hft/protocol/itch_codec.hpp"

using namespace hft::protocol::itch50;
using namespace hft::common;
using Clock = std::chrono::steady_clock;

// ---------------------------------------------------------------------------
// Provided infrastructure — do not modify
// ---------------------------------------------------------------------------

static uint32_t to_ticks(double price) {
    return static_cast<uint32_t>(std::round(price * 10000.0));
}

static void pad_symbol(char* dest, const std::string& sym) {
    std::memset(dest, ' ', 8);
    std::memcpy(dest, sym.c_str(), std::min<size_t>(sym.size(), 8));
}

struct BookOrder {
    uint64_t ref;
    char     side;
    uint32_t price_ticks;
    uint32_t qty;
};

// VenueStream wraps a single UDP endpoint and maintains enough book state to
// perform aggressive fills and named-order cancels. It is identical in spirit
// to the one in scenario_player.cpp.
struct VenueStream {
    hft::net::UdpSender                        sender;
    uint64_t                                   next_seq{1};
    uint64_t                                   next_ref{1001};
    std::unordered_map<uint64_t, BookOrder>    orders;
    std::unordered_map<std::string, uint64_t>  ids;

    VenueStream(const std::string& ip, int port)
        : sender{ip, static_cast<uint16_t>(port)} {}

    // Reset book state between loop iterations.
    void reset() { orders.clear(); ids.clear(); next_ref = 1001; next_seq = 1; }

    // Send an arbitrary ITCH message body, stamped with the next sequence number.
    void send_msg(char msg_type, const void* body, size_t body_len) {
        std::array<std::byte, 512> datagram{};
        auto body_span = std::span{reinterpret_cast<const std::byte*>(body), body_len};
        const size_t n = frame(msg_type, body_span, next_seq++, datagram);
        sender.send({datagram.data(), n});
    }

    // Add a passive resting order and track it. Returns the order reference number.
    uint64_t add_order(char side, double price_d, uint32_t qty,
                       const std::string& sym, const std::string& label = "") {
        const uint64_t ref = next_ref++;
        AddOrderMessage msg{};
        msg.order_reference_number = swap64(ref);
        msg.buy_sell_indicator     = side;
        msg.shares                 = swap32(qty);
        pad_symbol(msg.stock, sym);
        msg.price                  = swap32(to_ticks(price_d));
        send_msg('A', &msg, sizeof(msg));
        orders[ref] = {ref, side, to_ticks(price_d), qty};
        if (!label.empty()) ids[label] = ref;
        return ref;
    }

    // Simulate an aggressive sweep: fills resting orders on the opposite side
    // at best price first, up to `qty` shares.
    int aggressive(char aggressor_side, uint32_t qty) {
        const char resting = (aggressor_side == 'B') ? 'S' : 'B';
        std::vector<BookOrder*> candidates;
        for (auto& [r, o] : orders)
            if (o.side == resting) candidates.push_back(&o);
        std::sort(candidates.begin(), candidates.end(), [&](BookOrder* a, BookOrder* b) {
            return (resting == 'S') ? (a->price_ticks < b->price_ticks)
                                    : (a->price_ticks > b->price_ticks);
        });
        int execs = 0;
        for (BookOrder* o : candidates) {
            if (qty == 0) break;
            const uint32_t fill = std::min(qty, o->qty);
            OrderExecutedMessage msg{};
            msg.order_reference_number = swap64(o->ref);
            msg.executed_shares        = swap32(fill);
            msg.match_number           = swap64(next_ref++);
            send_msg('E', &msg, sizeof(msg));
            o->qty -= fill;
            qty    -= fill;
            if (o->qty == 0) orders.erase(o->ref);
            ++execs;
        }
        return execs;
    }

    // Cancel a previously labelled order.
    void cancel(const std::string& label) {
        auto it = ids.find(label);
        if (it == ids.end()) return;
        auto oit = orders.find(it->second);
        if (oit == orders.end()) { ids.erase(it); return; }
        OrderCancelMessage msg{};
        msg.order_reference_number = swap64(oit->second.ref);
        msg.canceled_shares        = swap32(oit->second.qty);
        send_msg('D', &msg, sizeof(msg));
        orders.erase(oit);
        ids.erase(it);
    }

    // Emit a single small random add or cancel to simulate baseline churn.
    // Keeps the book alive without changing the BBO.
    void noise_tick(const std::string& sym, double mid, std::mt19937& rng) {
        std::uniform_int_distribution<> coin(0, 1);
        std::uniform_real_distribution<> offset(0.03, 0.08);
        std::uniform_int_distribution<> qty_dist(1, 5);

        if (!orders.empty() && coin(rng) == 0) {
            // cancel a random existing order
            auto it = orders.begin();
            std::advance(it, std::uniform_int_distribution<size_t>(
                                 0, orders.size() - 1)(rng));
            OrderCancelMessage msg{};
            msg.order_reference_number = swap64(it->second.ref);
            msg.canceled_shares        = swap32(it->second.qty);
            send_msg('D', &msg, sizeof(msg));
            orders.erase(it);
        } else {
            // add a passive order away from the BBO
            const char   side  = coin(rng) == 0 ? 'B' : 'S';
            const double price = (side == 'B') ? mid - offset(rng)
                                               : mid + offset(rng);
            add_order(side, price, static_cast<uint32_t>(qty_dist(rng)), sym);
        }
    }
};

// Configuration block filled in by CLI parsing.
struct Config {
    std::string signal;
    bool        decoy     = false;
    std::string ip        = "127.0.0.1";
    int         base_port = 12345;
    int         gap_ms    = 50;
    bool        loop      = false;
};

// Publish a symmetric two-sided book with `depth` levels each side.
// bid_top / ask_top are the best bid/ask prices; levels step by `tick`.
static void publish_baseline(VenueStream& vs, const std::string& sym,
                              double bid_top, double ask_top,
                              double tick, int depth, uint32_t qty_per_level) {
    for (int i = 0; i < depth; ++i)
        vs.add_order('S', ask_top + i * tick, qty_per_level, sym);
    for (int i = 0; i < depth; ++i)
        vs.add_order('B', bid_top - i * tick, qty_per_level, sym);
}

// Emit `duration_ms` worth of baseline noise (one tick every ~10 ms).
[[maybe_unused]]
static void run_noise(VenueStream& vs, const std::string& sym, double mid,
                      int duration_ms, std::mt19937& rng) {
    const int ticks = duration_ms / 10;
    for (int i = 0; i < ticks; ++i) {
        vs.noise_tick(sym, mid, rng);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

// ---------------------------------------------------------------------------
// Groups 3 & 4: implement the four functions below.
//
// Each function receives:
//   vs_a     — VenueStream for Venue A (always used)
//   vs_b     — VenueStream for Venue B (xvenue only; ignore for others)
//   sym      — the instrument symbol
//   gap_ms   — the difficulty knob: how long the latency window is open
//   decoy    — if true, plant the surface pattern but do NOT follow through
//   rng      — shared random engine for any noise you need to add
//
// Wire format reminder:
//   Add passive order  — call vs.add_order(side, price, qty, sym)
//   Aggressive sweep   — call vs.aggressive(side, qty)
//   Cancel by label    — call vs.cancel(label)
//   Sleep N ms         — std::this_thread::sleep_for(std::chrono::milliseconds(N))
// ---------------------------------------------------------------------------

// 1. Order-book imbalance (README §Signal Event Designs §1)
//
// Required sequence:
//   a) Publish baseline book (already done before this call).
//   b) Emit baseline noise for ~200 ms so the book looks live.
//   c) Add large bid orders to tilt bid_vol / (bid_vol + ask_vol) above 0.70
//      for at least K=3 consecutive updates. This fires the signal.
//   d) Wait gap_ms (the latency window — a correct strategy buys here).
//   e) Emit an aggressive buy sweep that lifts the best ask(s), moving the BBO
//      up by 2–3 ticks. This is the payoff the strategy is trying to capture.
//
// Decoy variant: at step (c), add the large bids, wait ~30 ms, then CANCEL
// them before the sweep. The imbalance spikes then collapses with no price move.
// A naive detector that fired on the spike alone is now long with no payoff.
static void inject_imbalance(VenueStream& vs_a, VenueStream& /*vs_b*/,
                              const std::string& sym, int gap_ms, bool decoy,
                              std::mt19937& rng) {
    // TODO(group3,group4): implement the imbalance signal injection.
    // See the required sequence in the comment above and the event timeline
    // in README §Signal Event Designs §1 (t=0–250 ms for ABC).
    static_cast<void>(vs_a); static_cast<void>(sym);
    static_cast<void>(gap_ms); static_cast<void>(decoy); static_cast<void>(rng);
}

// 2. Cross-venue latency arbitrage (README §Signal Event Designs §2)
//
// Required sequence (two venues — vs_a = lead, vs_b = lag):
//   a) Both venues start at the same BBO (already published as baseline).
//   b) At t=0: on Venue A, an informed buyer sweeps the ask and adds new bids/asks
//      at higher prices — Venue A reprices to the new level immediately.
//   c) Venue B stays stale at the old price for exactly gap_ms.
//      During this window: A.bid > B.ask (the dislocation). A correct strategy
//      buys B at the stale ask and profits when B catches up.
//   d) After gap_ms: reprice Venue B to match Venue A. The dislocation closes.
//
// Decoy variant: make A reprice on a single tiny one-lot print, then snap back
// within a few ms — no real information, B should not follow.
static void inject_xvenue(VenueStream& vs_a, VenueStream& vs_b,
                           const std::string& sym, int gap_ms, bool decoy,
                           std::mt19937& rng) {
    // TODO(group3,group4): implement the cross-venue arbitrage signal.
    // See the required sequence above and the event timeline in README
    // §Signal Event Designs §2 (t=0–30 ms for XYZ).
    // Hint: the --gap-ms flag maps directly to the 30 ms window in the README.
    static_cast<void>(vs_a); static_cast<void>(vs_b); static_cast<void>(sym);
    static_cast<void>(gap_ms); static_cast<void>(decoy); static_cast<void>(rng);
}

// 3. Momentum (README §Signal Event Designs §3a)
//
// Required sequence:
//   a) Publish a deep ask-side book (many price levels above the current ask)
//      so the trend has room to run (already done as baseline).
//   b) Every ~20 ms, emit one aggressive buy that sweeps the current best ask
//      (one tick's worth of qty). The BBO lifts one tick per step.
//   c) Continue for at least 10 steps (≈ +10 ticks from start).
//      A robust strategy detects the fast-MA / slow-MA cross early and buys in.
//
// Decoy variant (momentum_fakeout): run 2–3 aggressive buy steps normally,
// then stop and do nothing — no continuation. A naive trend-follower buys in
// but there is no follow-through to capture.
static void inject_momentum(VenueStream& vs_a, VenueStream& /*vs_b*/,
                             const std::string& sym, int gap_ms, bool decoy,
                             std::mt19937& rng) {
    // TODO(group3,group4): implement the momentum signal.
    // See the required sequence above and the event timeline in README
    // §Signal Event Designs §3a (MOM, t=0–200 ms, 10 steps).
    // The gap_ms parameter controls the inter-step interval — a smaller gap
    // means the strategy must detect the trend earlier to still profit.
    static_cast<void>(vs_a); static_cast<void>(sym);
    static_cast<void>(gap_ms); static_cast<void>(decoy); static_cast<void>(rng);
}

// 4. Mean reversion (README §Signal Event Designs §3b)
//
// Required sequence:
//   a) Publish a thin, symmetric book around a stable mid (already done).
//   b) Emit baseline noise for ~100 ms so the mid looks stable.
//   c) One large aggressive buy sweeps multiple ask levels, jolting the mid
//      upward by 8–10 ticks. This is the spike to fade.
//   d) Wait gap_ms (a correct strategy sells short near the spike top here).
//   e) Refill ask liquidity back near the original BBO (add_order calls).
//      The mid reverts toward the pre-spike level. The strategy covers short.
//
// Contrast with momentum: identical surface pattern (mid just jumped), but
// the correct action here is to SELL, not buy. The distinguishing feature is
// that the move is thin and one-off with no follow-on aggressive flow.
static void inject_mean_reversion(VenueStream& vs_a, VenueStream& /*vs_b*/,
                                   const std::string& sym, int gap_ms, bool decoy,
                                   std::mt19937& rng) {
    // TODO(group3,group4): implement the mean-reversion signal.
    // See the required sequence above and the event timeline in README
    // §Signal Event Designs §3b (REV, t=100–150 ms).
    // Key: the spike must be followed by liquidity refill, not by more aggression.

    
    auto sell_orders = vs_a.orders
     | std::views::values
     | std::views::filter([](const BookOrder& o) { return o.side == 'S'; });

    if(sell_orders.empty()) throw std::runtime_error("No sell orders to sweep!");

    // (b)
    run_noise(vs_a, sym, 100.005, 100, rng);
    
    // lets just remove all sell orders and keep the last one
    // even if it changes from 100.01 to 100.1, the ticks it goes up by is only 4.5

    uint64_t max_price = std::ranges::max(sell_orders, {}, &BookOrder::price_ticks).price_ticks;
    double max_price_d = max_price / 10000.0;

    uint32_t qty_to_sweep = std::ranges::fold_left(
        sell_orders
        | std::views::filter([max_price](const BookOrder& o) { 
            return o.price_ticks < max_price; })
        | std::views::transform(&BookOrder::qty),
        0U, std::plus<>()
    );

    // (c)
    vs_a.aggressive('B', qty_to_sweep);

    // (d)
    std::this_thread::sleep_for(std::chrono::milliseconds(gap_ms));

    if(!decoy) {
        // (e)
        for (int i = 0; i < 9; ++i) {
            double price = 100.01 + i * 0.01;
            if(price >= max_price_d) break;
            vs_a.add_order('S', price, 5, sym);
        }
    }
}

// ---------------------------------------------------------------------------
// Provided — main entry point
// ---------------------------------------------------------------------------

int main(int argc, char** argv) {
    Config cfg;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--signal"    && i+1 < argc) cfg.signal    = argv[++i];
        else if (a == "--ip"        && i+1 < argc) cfg.ip        = argv[++i];
        else if (a == "--base-port" && i+1 < argc) cfg.base_port = std::stoi(argv[++i]);
        else if (a == "--gap-ms"    && i+1 < argc) cfg.gap_ms    = std::stoi(argv[++i]);
        else if (a == "--decoy")                    cfg.decoy     = true;
        else if (a == "--loop")                     cfg.loop      = true;
    }

    if (cfg.signal.empty()) {
        std::cerr << "Usage: signal_generator --signal <imbalance|xvenue|momentum|mean_reversion>\n"
                     "                        [--decoy] [--ip 127.0.0.1] [--base-port 12345]\n"
                     "                        [--gap-ms <N>] [--loop]\n";
        return 1;
    }

    std::mt19937 rng{std::random_device{}()};

    VenueStream vs_a{cfg.ip, cfg.base_port};
    VenueStream vs_b{cfg.ip, cfg.base_port + 1};

    std::cout << "[signal_generator] signal=" << cfg.signal
              << " gap_ms=" << cfg.gap_ms
              << (cfg.decoy ? " [DECOY]" : "")
              << "  venue_A=" << cfg.ip << ":" << cfg.base_port
              << "  venue_B=" << cfg.ip << ":" << (cfg.base_port + 1) << "\n";

    auto run_once = [&]() {
        vs_a.reset();
        vs_b.reset();

        if (cfg.signal == "imbalance") {
            // ABC: 100.01/100.02 BBO, 3-level book, 10 shares per level
            publish_baseline(vs_a, "ABC", 100.01, 100.02, 0.01, 3, 10);
            inject_imbalance(vs_a, vs_b, "ABC", cfg.gap_ms, cfg.decoy, rng);

        } else if (cfg.signal == "xvenue") {
            // XYZ: 50.00/50.01 BBO on both venues
            publish_baseline(vs_a, "XYZ", 50.00, 50.01, 0.01, 2, 10);
            publish_baseline(vs_b, "XYZ", 50.00, 50.01, 0.01, 2, 10);
            inject_xvenue(vs_a, vs_b, "XYZ", cfg.gap_ms, cfg.decoy, rng);

        } else if (cfg.signal == "momentum") {
            // MOM: 100.00/100.01 BBO, deep ask side (11 levels) for the trend to run
            publish_baseline(vs_a, "MOM", 100.00, 100.01, 0.01, 11, 10);
            inject_momentum(vs_a, vs_b, "MOM", cfg.gap_ms, cfg.decoy, rng);

        } else if (cfg.signal == "mean_reversion") {
            // REV: 100.00/100.01 BBO, thin book (5 shares per level)
            publish_baseline(vs_a, "REV", 100.00, 100.01, 0.01, 10, 5);
            inject_mean_reversion(vs_a, vs_b, "REV", cfg.gap_ms, cfg.decoy, rng);

        } else {
            std::cerr << "[signal_generator] Unknown signal: " << cfg.signal << "\n";
            return;
        }

        std::cout << "[signal_generator] Done.\n";
    };

    do { run_once(); } while (cfg.loop);
    return 0;
}
