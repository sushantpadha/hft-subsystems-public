#pragma once

#include "hft/interfaces/feed_handler.hpp"
#include "hft/rolling_buffer.hpp"
#include "hft/timestamp.hpp"
#include "hft/values.hpp"
#include <array>
#include <cassert>
#include <span>

namespace trading::strategy
{
using hft::BookUpdate, hft::IVenueState;
using hft::Price;
using hft::RollingBuffer;
static constexpr size_t MAX_VENUES = hft::MAX_VENUES;

struct SEContext {
    // ! constants ----------------------------
    static constexpr int      WINDOW_1             = 16;
    static constexpr int      WINDOW_2             = 32;
    static constexpr int      ACTIVE_CNT_THRESHOLD = 5;         // consecutive fresh updates to be active
    static constexpr uint64_t ACTIVE_NS_THRESHOLD  = 1'000'000; // 1ms ; freshness threshold of venue

    // ! state -------------------------------
    // ! make these atomic?
    std::array<BookUpdate,         MAX_VENUES> updates{};
    std::array<const IVenueState*, MAX_VENUES> states{};
    std::array<uint8_t,            MAX_VENUES> active_count{};

    std::array<RollingBuffer<Price, WINDOW_1>, MAX_VENUES> roll_1{};
    std::array<RollingBuffer<Price, WINDOW_2>, MAX_VENUES> roll_2{};

    // ! helpers -----------------------------
    static bool isFresh(const BookUpdate& update) {
        return !update.has_gap && hft::is_fresh(update.recv_ns, ACTIVE_NS_THRESHOLD);
    }

    bool isActive(size_t venue_id) const { return active_count[venue_id] >= ACTIVE_CNT_THRESHOLD; }

    // ! public methods ----------------------
    SEContext() = default;

    void init(std::span<const IVenueState*> venue_states) {
        active_count.fill(0);
        states.fill(nullptr);
        for (const auto* s : venue_states) {
            const auto vid = s->venue_id();
            if (s && vid < MAX_VENUES)
                states[vid] = s;
        }
    }

    void update(const BookUpdate& upd) {
        const auto vid = upd.venue_id;
        updates[vid] = upd; // ! always update, even if inactive
        assert(vid < MAX_VENUES);

        // ! update depending on staleness of upd
        if (!isFresh(upd)) {
            active_count[vid] = 0;
            return;
        }

        active_count[vid] += (active_count[vid] < ACTIVE_CNT_THRESHOLD);

        if (!isActive(vid)) return;

        const Price mid = (upd.ask_price + upd.bid_price) / 2;

        roll_1[vid].update(mid);
        roll_2[vid].update(mid);
    }
};

} // namespace trading::strategy
