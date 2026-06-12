// signal_generator: programmatically generates ITCH 5.0 market-data streams
// that embed the four trading signal patterns from README §Signal Event Designs.
//
// Unlike scenario_player (which replays a static JSON file), this tool builds
// each signal's mechanics directly in code. Groups 3 & 4 implement the four
// inject_* functions; everything else — VenueStream, baseline book, noise
// ticks, CLI parsing — is provided infrastructure.
//
// ---------------------------------------------------------------------------
// instead of fabricating ITCH directly,
// the generator behaves like a firm-side agent. It maintains a live view of
// the exchange book via a FeedHandler (read side) and injects each signal by
// sending REAL orders to the exchange over OUCH (write side). The exchange's
// matching engine + MD publisher then emit the resulting ITCH that strategies
// detect. The inject_* bodies are GRADED (AGENTS.md) and left to the student.
// ---------------------------------------------------------------------------
//
// Usage:
//   signal_generator --signal <imbalance|xvenue|momentum|mean_reversion>
//                    [--decoy] [--ip 127.0.0.1] [--base-port 12345]
//                    [--exchange-port 9001] [--gap-ms <N>] [--loop]
//
// Wire format: MoldUDP-lite frames over UDP (same as scenario_player and
//              feed_publisher). Venue A = base_port, Venue B = base_port+1.
//
// Groups 3 & 4 own this file. See README §Signal Event Designs for the
// required event timelines, the decoy variants, and the difficulty knobs.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include "hft/endian.hpp"
#include "hft/itch_50.hpp"
#include "hft/net/tcp.hpp"
#include "hft/net/udp.hpp"
#include "hft/ouch_42.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/protocol/ouch_codec.hpp"
#include "hft/interfaces/feed_handler.hpp"
#include "hft/interfaces/market_data_sink.hpp"
#include "hft/interfaces/venue.hpp"

#include "feed_handler/FeedHandler.hpp"
#include "hft/types.hpp"
#include <views>
#include <ranges>

using namespace hft::protocol::itch50;
using namespace hft::common;
using Clock = std::chrono::steady_clock;

// ---------------------------------------------------------------------------
// Provided infrastructure — do not modify
// (Several helpers below are unused under Plan B but kept intact; marked
//  [[maybe_unused]] so the strict -Werror build stays clean.)
// ---------------------------------------------------------------------------

[[maybe_unused]] static uint32_t to_ticks(double price) {
    return static_cast<uint32_t>(std::round(price * 10000.0));
}

[[maybe_unused]] static void pad_symbol(char* dest, const std::string& sym) {
    std::memset(dest, ' ', 8);
    std::memcpy(dest, sym.c_str(), std::min<size_t>(sym.size(), 8));
}

// Convert a symbol string ("ABC") into the space-padded hft::Symbol the
// domain types use. (Plan B helper — pure plumbing.)
static hft::Symbol to_symbol(const std::string& s) {
    hft::Symbol out{};
    out.fill(' ');
    std::memcpy(out.data(), s.c_str(), std::min<size_t>(s.size(), out.size()));
    return out;
}

struct BookOrder {
    uint64_t ref;
    char     side;
    uint32_t price_ticks;
    uint32_t qty;
};

// VenueStream wraps a single UDP endpoint and maintains enough book state to
// perform aggressive fills and named-order cancels. It is identical in spirit

// Configuration block filled in by CLI parsing.
struct Config {
    std::string signal;
    bool        decoy     = false;
    std::string ip        = "127.0.0.1";
    int         base_port = 12345;
    int         gap_ms    = 50;
    bool        loop      = false;
};



// ---------------------------------------------------------------------------
// Plan B node plumbing — NOT graded, AI-allowed (build wiring / networking
// infrastructure per AGENTS.md Exception 2).
// ---------------------------------------------------------------------------

// A do-nothing market-data sink. The agent reads depth through
// FeedHandler::get_venue_state(), not through this callback, so it is empty.
struct NullSink : public hft::IMarketDataSink {
    void on_book_update(const hft::BookUpdate&) override {}
};

struct SentBookOrder {
    BookOrder order;
    std::string token;
};

struct  OuchVenueClient : public hft::IVenueClient {
    int      fd_{-1};
    bool     connected_{false};
    uint64_t next_token_{100000};
    hft::net::UdpSender sender;
    uint64_t next_ref{1};
    uint32_t venue_id;
    std::unordered_map<uint64_t, SentBookOrder> orders;

    OuchVenueClient(const std::string& ip, int port, uint32_t venue_id):
        sender{ip, static_cast<uint16_t>(port)},
        venue_id(venue_id)
    {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd_ < 0) return;

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port   = htons(static_cast<uint16_t>(port));
        ::inet_pton(AF_INET, ip.c_str(), &addr.sin_addr);


        if (::connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
            std::cerr << "[signal_generator] OUCH connect to " << ip << ":" << port
                      << " failed — is the exchange running?\n";
            ::close(fd_);
            fd_ = -1;
            return;
        }

        connected_ = true;
        std::cout << "[signal_generator] OUCH connected to " << ip << ":" << port << "\n";
    }

    ~OuchVenueClient() { if (fd_ >= 0) ::close(fd_); }

    OuchVenueClient(const OuchVenueClient&)            = delete;
    OuchVenueClient& operator=(const OuchVenueClient&) = delete;

    // Next unique 14-char OUCH order token.
    std::string make_token() {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%014llu",
                      static_cast<unsigned long long>(next_token_++));
        return std::string(buf, 14);
    }
    std::string send_order(const hft::CancelOrder& order) {
        if (!connected_) return {};

        const std::string token = make_token();
        hft::protocol::ouch42::CancelOrderMessage msg{};
        char token_buf[24];
        std::snprintf(token_buf, sizeof(token_buf), "%014llu",
                      static_cast<unsigned long long>(order.cancel_order));
        std::memcpy(msg.user_order_token, token_buf, 14);
        msg.message_type ='X';
        msg.shares = swap32( order.shares);
        std::array<std::byte, sizeof(msg)> buf{};
        hft::protocol::ouch42::encode_cancel_order(msg, buf);
        hft::net::write_all(fd_, buf);
        return token;
    }


    // Send an EnterOrder and RETURN its token (empty string on failure) so the
    // caller can cancel/replace it later. This is what inject_* should call.
    std::string send_order(const hft::ChildOrder& order) {
        if (!connected_) return {};

        const std::string token = make_token();
        hft::protocol::ouch42::EnterOrderMessage msg{};
        msg.message_type = 'O';
        std::memcpy(msg.user_order_token, token.data(), 14);
        msg.buy_sell_indicator = (order.side == hft::Side::Buy) ? 'B' : 'S';
        msg.shares             = swap32(order.quantity);
        std::memcpy(msg.stock, order.symbol.data(), 8);
        msg.price              = swap32(static_cast<uint32_t>(order.price));
        msg.time_in_force      = swap32(99999u);  // GTC (price crossing drives the sweep)
        msg.display            = 'Y';
        msg.capacity           = 'O';
        msg.intermarket_sweep  = 'N';
        msg.minimum_quantity   = 0;
        msg.cross_type         = 'N';
        msg.customer_type      = 'N';

        std::array<std::byte, sizeof(msg)> buf{};
        hft::protocol::ouch42::encode_enter_order(msg, buf);
        if (!hft::net::write_all(fd_, buf)) return {};
        return token;
    }

    uint64_t add_order(char side, double price_d, uint32_t qty,
                       const std::string& sym, const std::string& label = "") {
        const uint64_t ref = next_ref++;
        hft::ChildOrder msg{
            .child_id = swap64(ref),
            // .symbol 
            .side = (side == 'B' ? hft::Side::Buy : hft::Side::Sell),
            .price = to_ticks(price_d),
            .quantity = qty,
            .tif = hft::TimeInForce::Day,
            .venue_id = venue_id
        };

        pad_symbol(msg.symbol.data(), sym);

        const std::string token = send_order(msg);
        orders[ref] = {
            {ref, side, to_ticks(price_d), qty}
        
        };
        // if (!label.empty()) ids[label] = ref;
        return ref;
    }

    // Cancel a previously sent order by token. shares = 0 cancels the remainder.
    // (No encode_cancel_order in the codec, so we frame CancelOrderMessage 'X'
    //  directly — the struct is POD and the gateway reads it the same way.)
    void cancel(const std::string& token, uint32_t shares = 0) {
        if (!connected_ || token.size() < 14) return;
        hft::protocol::ouch42::CancelOrderMessage msg{};
        msg.message_type = 'X';
        std::memcpy(msg.user_order_token, token.data(), 14);
        msg.shares = swap32(shares);
        std::array<std::byte, sizeof(msg)> buf{};
        std::memcpy(buf.data(), &msg, sizeof(msg));
        hft::net::write_all(fd_, buf);
    }

    void noise_tick(const std::string& sym, double mid, std::mt19937& rng) {
        std::uniform_int_distribution<> coin(0, 1);
        std::uniform_real_distribution<> offset(0.03, 0.08);
        std::uniform_int_distribution<> qty_dist(1, 5);

        if (!orders.empty() && coin(rng) == 0) {
            // cancel a random existing order
            auto it = orders.begin();
            std::advance(it, std::uniform_int_distribution<size_t>(
                                 0, orders.size() - 1)(rng));
            
            cancel(it->second.token, swap32(it->second.order.qty));
            orders.erase(it);
        } else {
            // add a passive order away from the BBO
            const char   side  = coin(rng) == 0 ? 'B' : 'S';
            const double price = (side == 'B') ? mid - offset(rng)
                                               : mid + offset(rng);
            add_order(side, price, static_cast<uint32_t>(qty_dist(rng)), sym);
        }
    }

    // int aggressive(char aggressor_side, uint32_t qty) {
    //     const char resting = (aggressor_side == 'B') ? 'S' : 'B';
    //     std::vector<BookOrder*> candidates;
    //     for (auto& [r, o] : orders)
    //         if (o.side == resting) candidates.push_back(&o);
    //     std::sort(candidates.begin(), candidates.end(), [&](BookOrder* a, BookOrder* b) {
    //         return (resting == 'S') ? (a->price_ticks < b->price_ticks)
    //                                 : (a->price_ticks > b->price_ticks);
    //     });
    //     int execs = 0;
    //     for (BookOrder* o : candidates) {
    //         if (qty == 0) break;
    //         const uint32_t fill = std::min(qty, o->qty);
    //         OrderExecutedMessage msg{};
    //         msg.order_reference_number = swap64(o->ref);
    //         msg.executed_shares        = swap32(fill);
    //         msg.match_number           = swap64(next_ref++);
    //         send_msg('E', &msg, sizeof(msg));
    //         o->qty -= fill;
    //         qty    -= fill;
    //         if (o->qty == 0) orders.erase(o->ref);
    //         ++execs;
    //     }
    //     return execs;
    // }
    

    // IVenueClient contract: thin wrapper over send_order.
    hft::SendResult send(const hft::ChildOrder& order) override {
        return send_order(order).empty() ? hft::SendResult{hft::SendStatus::Disconnected}
                                         : hft::SendResult{hft::SendStatus::Sent};
    }
    hft::SendResult send(const hft::CancelOrder& order) override {
        return send_order(order).empty() ? hft::SendResult{hft::SendStatus::Disconnected}
                                         : hft::SendResult{hft::SendStatus::Sent};
    }


};


// Publish a symmetric two-sided book with `depth` levels each side.
// bid_top / ask_top are the best bid/ask prices; levels step by `tick`.
[[maybe_unused]] static void publish_baseline(OuchVenueClient& vs, const std::string& sym,
                              double bid_top, double ask_top,
                              double tick, int depth, uint32_t qty_per_level) {
    for (int i = 0; i < depth; ++i)
        vs.add_order('S', ask_top + i * tick, qty_per_level, sym);
    for (int i = 0; i < depth; ++i)
        vs.add_order('B', bid_top - i * tick, qty_per_level, sym);
}

// Emit `duration_ms` worth of baseline noise (one tick every ~10 ms).
[[maybe_unused]]
static void run_noise(OuchVenueClient& vs, const std::string& sym, double mid,
                      int duration_ms, std::mt19937& rng) {
    const int ticks = duration_ms / 10;
    for (int i = 0; i < ticks; ++i) {
        vs.noise_tick(sym, mid, rng);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}


// Minimal OUCH-over-TCP order sender. Mirrors TcpVenueClient in
// trading_firm/main.cpp, but without the RiskGateway / exec-report plumbing,
// since this tool only needs to push orders onto the wire.
// Everything an inject_* function needs: where to send orders (client_a/_b),
// where to read live book depth (feed + venue ids), and the run parameters.
struct InjectCtx {
    OuchVenueClient*                  client_a{};   // concrete: exposes send_order + cancel
    OuchVenueClient*                  client_b{};   // only used by xvenue
    const trading::feed::FeedHandler* feed{};
    std::mutex*                       book_mtx{};   // guards reads of the live book
    hft::VenueId                      venue_a{1};
    hft::VenueId                      venue_b{2};
    std::string                       sym;
    int                               gap_ms{50};
    bool                              decoy{false};
    std::mt19937*                     rng{};
};

// Seed a symmetric baseline book on the exchange by sending passive OUCH orders.
// Plan B scaffolding: the exchange book starts empty, and a signal needs resting
// liquidity to tilt and to sweep — the agent plays the resting market makers.
static void seed_baseline(OuchVenueClient& c, const std::string& sym,
                          double bid_top, double ask_top, double tick,
                          int depth, uint32_t qty, hft::VenueId venue) {
    const hft::Symbol s = to_symbol(sym);
    auto post = [&](hft::Side side, double px) {
        hft::ChildOrder o{};
        o.symbol   = s;
        o.side     = side;
        o.price    = static_cast<hft::Price>(to_ticks(px));
        o.quantity = qty;
        o.tif      = hft::TimeInForce::Day;
        o.venue_id = venue;
        c.send_order(o);
    };
    for (int i = 0; i < depth; ++i) post(hft::Side::Sell, ask_top + i * tick);
    for (int i = 0; i < depth; ++i) post(hft::Side::Buy,  bid_top - i * tick);
}

// ---------------------------------------------------------------------------
// Groups 3 & 4: implement the four functions below — GRADED, your own work.
//
// Reading live depth (NOTE: FeedHandler::get_venue_state is still a Group 1
// stub that returns nullptr — null-check it, and coordinate with Group 1
// before you rely on depth reads):
//   const hft::IVenueState* st = ctx.feed->get_venue_state(ctx.venue_a);
//   st->bbo(sym);  st->depth_qty(sym, hft::Side::Buy, level);  st->depth_price(...);
//
// Sending an order (this is how you inject under Plan B):
//   hft::ChildOrder c{};
//   c.symbol = /*Symbol*/;  c.side = hft::Side::Buy;  c.price = /*ticks*/;
//   c.quantity = /*shares*/; c.tif = hft::TimeInForce::Day; c.venue_id = ctx.venue_a;
//   ctx.client_a->send(c);                 // TimeInForce::Ioc for an aggressive sweep
//
// Sleep N ms:  std::this_thread::sleep_for(std::chrono::milliseconds(ctx.gap_ms));
// ---------------------------------------------------------------------------

// 1. Order-book imbalance (README §Signal Event Designs §1)
//
// Required sequence:
//   a) Baseline liquidity must exist on the exchange (decide who seeds it).
//   b) Send large passive BID orders to tilt bid_vol / (bid_vol + ask_vol)
//      above 0.70 for at least K=3 consecutive updates. This fires the signal.
//   c) Wait gap_ms (the latency window — a correct strategy buys here).
//   d) Send an aggressive BUY that lifts the best ask(s), moving the BBO up by
//      2–3 ticks. This is the payoff the strategy is trying to capture.
//
// Decoy variant: at step (b), add the large bids, wait ~30 ms, then CANCEL them
// before the sweep. The imbalance spikes then collapses with no price move.
static void inject_imbalance(InjectCtx& ctx) {
    const hft::Symbol sym = to_symbol(ctx.sym);
    constexpr int TOP_N = 3;

    // (a) Seed baseline liquidity, then wait until our feed reflects it — the
    //     orders must round-trip exchange -> matching engine -> MD publisher ->
    //     our feed thread before get_venue_state() shows any depth.
    seed_baseline(*ctx.client_a, ctx.sym, 100.01, 100.02, 0.01, TOP_N, 10, ctx.venue_a);
    for (int i = 0; i < 200; ++i) {  // ~2s cap
        bool ready = false;
        {
            std::lock_guard<std::mutex> lk(*ctx.book_mtx);
            const hft::IVenueState* st = ctx.feed->get_venue_state(ctx.venue_a);
            ready = st && st->depth_at(sym, hft::Side::Sell, 0).qty > 0;
        }
        if (ready) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // Snapshot the book under the lock — the feed thread mutates it concurrently,
    // and get_venue_state() returns a pointer INTO that live structure, so we copy
    // out the scalars we need and never deref the pointer outside the lock.
    hft::Quantity bid_vol = 0, ask_vol = 0;
    hft::Price    best_bid = 0, best_ask = 0;
    bool          have_book = false;
    {
        std::lock_guard<std::mutex> lk(*ctx.book_mtx);
        const hft::IVenueState* st = ctx.feed->get_venue_state(ctx.venue_a);
        if (st) {
            have_book = true;
            for (int lvl = 0; lvl < TOP_N; ++lvl) {
                bid_vol += st->depth_at(sym, hft::Side::Buy,  lvl).qty;
                ask_vol += st->depth_at(sym, hft::Side::Sell, lvl).qty;
            }
            best_bid = st->depth_at(sym, hft::Side::Buy,  0).price;
            best_ask = st->depth_at(sym, hft::Side::Sell, 0).price;
        }
    }
    if (!have_book) {
        std::cerr << "[imbalance] no venue state yet — is the exchange publishing "
                     "ITCH on the --base-port this agent is listening on?\n";
        return;
    }

    hft::Quantity x = (bid_vol == 0) ? 1 : bid_vol;
    while (3 * x <= 7 * ask_vol) x *= 2;
    const hft::Quantity extra = (x > bid_vol) ? (x - bid_vol) : 0;

    if (extra > 0) {
        hft::ChildOrder big_bid{};
        big_bid.symbol   = sym;
        big_bid.side     = hft::Side::Buy;
        big_bid.price    = best_bid;
        big_bid.quantity = extra;
        big_bid.tif      = hft::TimeInForce::Day;
        big_bid.venue_id = ctx.venue_a;
        const std::string bid_token = ctx.client_a->send_order(big_bid);

        if (ctx.decoy) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            ctx.client_a->cancel(bid_token);
            return;
        }
    }
    if (ctx.decoy) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(ctx.gap_ms));

    // Re-read sweep size under the lock — do NOT reuse the earlier pointer, the
    // book may have moved during the sleep.
    hft::Quantity sweep_qty = 0;
    {
        std::lock_guard<std::mutex> lk(*ctx.book_mtx);
        const hft::IVenueState* st = ctx.feed->get_venue_state(ctx.venue_a);
        if (st)
            sweep_qty = st->depth_at(sym, hft::Side::Sell, 0).qty
                      + st->depth_at(sym, hft::Side::Sell, 1).qty;
    }

    hft::ChildOrder sweep{};
    sweep.symbol   = sym;
    sweep.side     = hft::Side::Buy;
    sweep.price    = best_ask + 300;
    sweep.quantity = (sweep_qty == 0) ? 10 : sweep_qty;
    sweep.tif      = hft::TimeInForce::Ioc;
    sweep.venue_id = ctx.venue_a;
    ctx.client_a->send_order(sweep);
}

// 2. Cross-venue latency arbitrage (README §Signal Event Designs §2)
//
// Required sequence (ctx.client_a = lead venue, ctx.client_b = lag venue):
//   a) Both venues start at the same BBO.
//   b) On Venue A, trade to reprice up immediately (aggressive buy + new quotes).
//   c) Leave Venue B untouched for gap_ms so A.bid > B.ask (the dislocation).
//   d) After gap_ms, reprice Venue B to match. The dislocation closes.
//
// Decoy variant: make A reprice on a single tiny one-lot print, then snap back
// within a few ms — no real information, B should not follow.
static void inject_xvenue(InjectCtx& ctx) {
    // TODO: GRADED — implement the cross-venue arbitrage signal.
    // README §Signal Event Designs §2 (XYZ). gap_ms maps to the 30 ms window.
    (void)ctx;
}

// 3. Momentum (README §Signal Event Designs §3a)
//
// Required sequence:
//   a) A deep ask-side book must exist so the trend has room to run.
//   b) Every ~gap_ms, send one aggressive BUY that sweeps the current best ask
//      (one tick's worth of qty). The BBO lifts one tick per step.
//   c) Continue for at least 10 steps (≈ +10 ticks), backed by sustained flow.
//
// Decoy variant: run 2–3 aggressive buy steps, then stop — no continuation.
static void inject_momentum(InjectCtx& ctx) {
    // TODO: GRADED — implement the momentum signal.
    // README §Signal Event Designs §3a (MOM, 10 steps).
    (void)ctx;
}

// 4. Mean reversion (README §Signal Event Designs §3b)
//
// Required sequence:
//   a) A thin, symmetric book around a stable mid must exist.
//   b) One large aggressive BUY sweeps multiple ask levels, jolting the mid
//      up by 8–10 ticks. This is the spike to fade.
//   c) Wait gap_ms (a correct strategy sells short near the spike top).
//   d) Refill ask liquidity near the original BBO (passive sell orders) so the
//      mid reverts. The strategy covers short.
//
// Contrast with momentum: identical surface pattern, but thin/one-off with no
// follow-on flow — the correct action is to SELL, not buy.
static void inject_mean_reversion(InjectCtx& ctx) {
    // TODO(group3,group4): implement the mean-reversion signal.
    // See the required sequence above and the event timeline in README
    // §Signal Event Designs §3b (REV, t=100–150 ms).
    // Key: the spike must be followed by liquidity refill, not by more aggression.

    const hft::Symbol sym = to_symbol(ctx.sym);
    constexpr int TOP_N = 3;
    const hft::IVenueState* st = ctx.feed->get_venue_state(ctx.venue_a);
    
    if (!st)
        throw std::runtime_error("FeedHandler get_venue_state not implemented");
    
    if(ctx.client_a == nullptr) 
        throw std::runtime_error("No Venue Specified to inject_mean_reversion");
    
    
    std::vector<hft::DepthEntry> sell_orders;
    for(int i = 0; ; i++) {
        hft::DepthEntry entry = st->depth_at(sym, hft::Side::Sell, i);
        if(entry.price == 0 && entry.qty == 0) break;
        sell_orders.push_back(entry);
    }

    if(sell_orders.empty()) throw std::runtime_error("No sell orders to sweep!");

    // (b)
    run_noise(*ctx.client_a, ctx.sym, 100.005, 100, ctx.rng);
    
    // lets just remove all sell orders and keep the last one
    // even if it changes from 100.01 to 100.1, the ticks it goes up by is only 4.5

    uint64_t max_price = std::ranges::max(sell_orders, {}, &hft::DepthEntry::price).price;
    double max_price_d = max_price / 10000.0;

    auto quantities =
        sell_orders
        | std::views::filter([max_price](const hft::DepthEntry& o) {
            return o.price < max_price;
        })
        | std::views::transform([](const hft::DepthEntry& o) {
            return o.qty;
        });

    uint32_t qty_to_sweep =
        std::accumulate(
            quantities.begin(),
            quantities.end(),
            uint32_t{0}
        );

    // (c)
    ctx.client_a->aggressive('B', qty_to_sweep);                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         nive('B', qty_to_sweep);

    // (d)
    std::this_thread::sleep_for(std::chrono::milliseconds(ctx.gap_ms));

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
// Provided — main entry point (Plan B wiring)
// ---------------------------------------------------------------------------

int main(int argc, char** argv) {
    Config cfg;
    int exchange_port = 9001;   // OUCH order-entry port (Venue A); Venue B = +1

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--signal"        && i+1 < argc) cfg.signal    = argv[++i];
        else if (a == "--ip"            && i+1 < argc) cfg.ip        = argv[++i];
        else if (a == "--base-port"     && i+1 < argc) cfg.base_port = std::stoi(argv[++i]);  // ITCH feed-in port (Venue A)
        else if (a == "--exchange-port" && i+1 < argc) exchange_port = std::stoi(argv[++i]);
        else if (a == "--gap-ms"        && i+1 < argc) cfg.gap_ms    = std::stoi(argv[++i]);
        else if (a == "--decoy")                        cfg.decoy     = true;
        else if (a == "--loop")                         cfg.loop      = true;
    }

    if (cfg.signal.empty()) {
        std::cerr << "Usage: signal_generator --signal <imbalance|xvenue|momentum|mean_reversion>\n"
                     "                        [--decoy] [--ip 127.0.0.1] [--base-port 12345]\n"
                     "                        [--exchange-port 9001] [--gap-ms <N>] [--loop]\n";
        return 1;
    }

    std::mt19937 rng{std::random_device{}()};

    // --- write side: OUCH order senders (one per venue) ---
    OuchVenueClient client_a{cfg.ip, exchange_port, 0};
    OuchVenueClient client_b{cfg.ip, exchange_port + 1, 1};  // only used by xvenue

    // --- read side: FeedHandler fed from the exchange's ITCH feed ---
    NullSink sink;
    trading::feed::FeedHandler feed{sink};

    // Background receive loop(s) keep the FeedHandler's book current.
    // NOTE: the feed thread writes the book while an inject_* reads it from the
    // main thread — a data race. It's harmless today (get_venue_state is a
    // nullptr stub) but must be made safe (single-writer / locking) once Group 1
    // implements depth reads.
    std::atomic<bool> stop{false};
    std::mutex        book_mtx;   // guards the FeedHandler book: feed thread vs inject reads
    auto feed_loop = [&](uint16_t port, hft::VenueId vid) {
        hft::net::UdpReceiver rx{port};
        if (!rx.is_valid()) {
            std::cerr << "[signal_generator] failed to bind ITCH feed port " << port << "\n";
            return;
        }
        rx.set_timeout_ms(100);
        std::array<std::byte, 1500> buf{};
        while (!stop.load(std::memory_order_relaxed)) {
            auto r = rx.recv(buf);
            if (!r.ok()) continue;  // timeout / transient
            std::lock_guard<std::mutex> lk(book_mtx);
            feed.handle_packet(reinterpret_cast<const char*>(buf.data()), r.value(), vid);
        }
    };

    std::thread feed_a{feed_loop, static_cast<uint16_t>(cfg.base_port), hft::VenueId{1}};
    std::thread feed_b;
    if (cfg.signal == "xvenue")
        feed_b = std::thread{feed_loop, static_cast<uint16_t>(cfg.base_port + 1), hft::VenueId{2}};

    std::cout << "[signal_generator] signal=" << cfg.signal
              << " gap_ms=" << cfg.gap_ms << (cfg.decoy ? " [DECOY]" : "")
              << "  OUCH->" << cfg.ip << ":" << exchange_port
              << "  ITCH feed :" << cfg.base_port << "\n";

    InjectCtx ctx{};
    ctx.client_a = &client_a;
    ctx.client_b = &client_b;
    ctx.feed     = &feed;
    ctx.book_mtx = &book_mtx;
    ctx.venue_a  = hft::VenueId{1};
    ctx.venue_b  = hft::VenueId{2};
    ctx.gap_ms   = cfg.gap_ms;
    ctx.decoy    = cfg.decoy;
    ctx.rng      = &rng;

    auto run_once = [&]() {
        if      (cfg.signal == "imbalance")      { ctx.sym = "ABC"; inject_imbalance(ctx); }
        else if (cfg.signal == "xvenue")         { ctx.sym = "XYZ"; inject_xvenue(ctx); }
        else if (cfg.signal == "momentum")       { ctx.sym = "MOM"; inject_momentum(ctx); }
        else if (cfg.signal == "mean_reversion") { ctx.sym = "REV"; inject_mean_reversion(ctx); }
        else { std::cerr << "[signal_generator] Unknown signal: " << cfg.signal << "\n"; return; }
        std::cout << "[signal_generator] Done.\n";
    };

    do { run_once(); } while (cfg.loop);

    stop.store(true, std::memory_order_relaxed);
    if (feed_a.joinable()) feed_a.join();
    if (feed_b.joinable()) feed_b.join();
    return 0;
}
