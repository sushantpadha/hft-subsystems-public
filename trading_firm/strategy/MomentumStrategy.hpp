#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"

#include <array>
#include <cstdint>

namespace trading::strategy {

constexpr std::size_t MAX_VENUES  = 4;
constexpr std::size_t MAX_SYMBOLS = 16;
constexpr std::size_t FAST_N      = 4;
constexpr std::size_t SLOW_N      = 16;
constexpr hft::Price DELTA = 100;

struct PriceSeries {
    std::array<int64_t, SLOW_N> mids{};
    std::size_t head{0};
    std::size_t count{0};
    int64_t fast_sum{0};
    int64_t slow_sum{0};
    int8_t prev_sign{0};
};


class MomentumStrategy : public hft::IStrategy {
private:
    PriceSeries series_[MAX_VENUES][MAX_SYMBOLS];
    hft::Symbol known_[MAX_SYMBOLS];
    std::size_t symbol_count{0};

    void momentum_signal_handler(hft::VenueId venue_id, std::size_t symbol_id,
                                 hft::Price bid_price, hft::Price ask_price, hft::ISmartOrderRouter& sor);

public:
    void on_update(const hft::BookUpdate& update, hft::ISmartOrderRouter& sor) override;
};

}  // namespace trading::strategy
