#pragma once

#include "hft/interfaces/feed_handler.hpp"
#include "hft/rolling_buffer.hpp"
#include "hft/timestamp.hpp"
#include "hft/values.hpp"
#include <array>
#include <span>
#include <unordered_map>

namespace trading::strategy {

using hft::BookUpdate, hft::IVenueState;
using hft::Price, hft::Quantity, hft::Side, hft::SymbolId;
using hft::RollingBuffer;
using hft::INVALID_SYMBOL_ID;

static constexpr size_t MAX_VENUES  = hft::MAX_VENUES;
static constexpr size_t MAX_SYMBOLS = hft::MAX_SYMBOLS;
static constexpr size_t MAX_BOOKS   = hft::MAX_BOOKS;

struct SEContext {
    // -- constants ----------------------------------------------------
    // powers of 2 required by RollingBuffer
    // all stored values are double-tick (bid+ask), so avg/stddev are also double-tick
    // strategies compare double-tick diff against double-tick threshold so no extra factor needed
    static constexpr int      WINDOW_FAST          = 4;
    static constexpr int      WINDOW_SLOW          = 16;
    static constexpr int      ACTIVE_CNT_THRESHOLD = 5;
    static constexpr uint64_t ACTIVE_NS_THRESHOLD  = 1'000'000; // 1 ms
    static constexpr double   IMBALANCE_THRESHOLD  = 0.70;
    static constexpr int      DEPTH_LEVELS         = 3;

    // -- per-venue ----------------------------------------------------
    std::array<const IVenueState*, MAX_VENUES> states{};
    std::array<uint8_t,            MAX_VENUES> active_count{};
    std::unordered_map<hft::Symbol, int64_t>   net_position_{};

    // -- per-(venue, symbol), flat index via book_index(vid, sid) -----
    std::array<BookUpdate,                           MAX_BOOKS> updates{};
    std::array<RollingBuffer<Price, WINDOW_FAST>,    MAX_BOOKS> roll_fast{};
    std::array<RollingBuffer<Price, WINDOW_SLOW>,    MAX_BOOKS> roll_slow{};
    std::array<RollingBuffer<Price, WINDOW_SLOW>,    MAX_BOOKS> flow_buf{};  // signed: +buy, -sell
    std::array<int,                                  MAX_BOOKS> persistence{};  // consecutive ticks above IMBALANCE_THRESHOLD
    std::array<Price,                                MAX_BOOKS> baseline_stddev{};

    // Symbol table is owned by FH; SE looks up via venue state

    // -- helpers ------------------------------------------------------
    static bool isFresh(const BookUpdate &u) noexcept {
        return !u.has_gap && u.recv_ns != 0 &&
               hft::is_fresh(u.recv_ns, ACTIVE_NS_THRESHOLD);
    }

    bool isActive(size_t vid) const noexcept {
        return active_count[vid] >= ACTIVE_CNT_THRESHOLD;
    }

    SymbolId lookup_symbol(const BookUpdate &u) const noexcept {
        return states[u.venue_id]->lookup_symbol(u.symbol);
    }

    // -- metric accessors (call only after isActive + roll_slow.full) --
    // ! double the real value to not lose precision
    Price mid(uint32_t idx) const noexcept {
        return updates[idx].bid_price + updates[idx].ask_price;
    }

    Price fast_ma(uint32_t idx) const noexcept { return roll_fast[idx].avg(); }
    Price slow_ma(uint32_t idx) const noexcept { return roll_slow[idx].avg(); }
    Price mid_stddev(uint32_t idx) const noexcept { return roll_slow[idx].stddev(); }

    // rolling sum of signed aggressor flow over WINDOW_SLOW ticks.
    Price signed_flow(uint32_t idx) const noexcept { return flow_buf[idx].sum(); }

    // top-DEPTH_LEVELS bid/(bid+ask) ratio. Returns 0.5 if no depth.
    double imbalance(uint32_t idx) const noexcept {
        const IVenueState *vs = states[updates[idx].venue_id];
        if (!vs) return 0.5;
        const auto &sym = updates[idx].symbol;
        double bid_vol = 0, ask_vol = 0;
        for (int lv = 0; lv < DEPTH_LEVELS; ++lv) {
            bid_vol += vs->depth_at(sym, Side::Buy,  lv).qty;
            ask_vol += vs->depth_at(sym, Side::Sell, lv).qty;
        }
        const double total = bid_vol + ask_vol;
        return total > 0.0 ? bid_vol / total : 0.5;
    }

    int persistence_count(uint32_t idx) const noexcept { return persistence[idx]; }

    // -- lifecycle ----------------------------------------------------
    SEContext() = default;

    void init(std::span<const IVenueState *> venue_states) {
        active_count.fill(0);
        states.fill(nullptr);
        for (const auto *s : venue_states) {
            if (!s) continue;
            const auto vid = s->venue_id();
            if (vid < MAX_VENUES)
                states[vid] = s;
        }
    }

    void update(const BookUpdate &upd) {
        const auto vid = upd.venue_id;
        if (vid >= MAX_VENUES) return;

        const IVenueState *vs_lookup = states[vid];
        if (!vs_lookup) return;
        const SymbolId sid = vs_lookup->lookup_symbol(upd.symbol);
        if (sid == INVALID_SYMBOL_ID) return;

        const uint32_t idx = hft::book_index(static_cast<uint8_t>(vid), static_cast<uint16_t>(sid));

        updates[idx] = upd;

        if (!isFresh(upd)) {
            active_count[vid] = 0;
            return;
        }

        if (active_count[vid] < ACTIVE_CNT_THRESHOLD)
            ++active_count[vid];

        if (!isActive(vid)) return;

        const Price m = mid(idx);
        roll_fast[idx].update(m);
        baseline_stddev[idx] = roll_slow[idx].full() ? roll_slow[idx].stddev() : Price{0};
        roll_slow[idx].update(m);

        // signed aggressive flow
        if (upd.last_trade_qty > 0) {
            const Price sq = (upd.aggressor_side == Side::Buy)
                           ? Price(upd.last_trade_qty)
                           : -Price(upd.last_trade_qty);
            flow_buf[idx].update(sq);
        }

        // depth imbalance persistence counter
        const IVenueState *vs = states[vid];
        if (vs) {
            if (imbalance(idx) > IMBALANCE_THRESHOLD)
                ++persistence[idx];
            else
                persistence[idx] = 0;
        }
    }
};

} // namespace trading::strategy
