#include "MomentumStrategy.hpp"

#include <algorithm>
#include <iostream>

namespace trading::strategy {

void MomentumStrategy::on_update(const hft::BookUpdate& update, hft::ISmartOrderRouter& sor) {
    const hft::VenueId current_venue  = update.venue_id;
    const hft::Symbol  current_symbol = update.symbol;

    if (current_venue >= MAX_VENUES) {
        return;
    }

    std::size_t symbol_id = std::find(known_, known_ + symbol_count, current_symbol) - known_;
    if (symbol_id == symbol_count) {
        if (symbol_count < MAX_SYMBOLS) {
            known_[symbol_count++] = current_symbol;
        } else {
            std::cerr << "Max symbol limit reached." << std::endl;
            return;
        }
    }

    // int64_t mid_price = (update.bid_price + update.ask_price) / 2;

    momentum_signal_handler(current_venue, symbol_id, update.bid_price, update.ask_price, sor);
}

void MomentumStrategy::momentum_signal_handler(hft::VenueId venue_id, std::size_t symbol_id,
                                               hft::Price bid_price, hft::Price ask_price, hft::ISmartOrderRouter& sor) {
    
    auto& series = series_[venue_id][symbol_id];
    
    if (series.count == SLOW_N) {
        series.slow_sum -= series.mids[series.head];
    }
    std::size_t fast_leave = (series.head + SLOW_N - FAST_N) & (SLOW_N - 1);
    if (series.count >= FAST_N) {
        series.fast_sum -= series.mids[fast_leave];
    }
    hft::Price mid_price = (bid_price + ask_price) / 2;
    series.mids[series.head] = mid_price;
    series.fast_sum += mid_price;
    series.slow_sum += mid_price;

    if (series.count < SLOW_N) {
        ++series.count;
    }

    series.head = (series.head + 1) & (SLOW_N - 1);

    if (series.count >= FAST_N) {
        int64_t fast_avg = series.fast_sum / std::min(series.count, static_cast<std::size_t>(FAST_N));
        int64_t slow_avg = series.slow_sum / series.count;

        int8_t current_sign = (fast_avg - slow_avg) > 0 ? 1 : ((fast_avg - slow_avg) < 0 ? -1 : 0);
        if (current_sign != 0 && current_sign != series.prev_sign) {
            std::cout << "Momentum signal detected for symbol_id " << symbol_id
                      << " on venue_id " << static_cast<int>(venue_id)
                      << ": fast_avg=" << fast_avg
                      << ", slow_avg=" << slow_avg
                      << ", mid_price=" << mid_price
                      << "\n";
            hft::ParentOrder parent{};
            parent.symbol = known_[symbol_id];
            parent.qty = 10;
            parent.tif = hft::TimeInForce::Ioc;
            parent.venue_id = venue_id;
            if(current_sign > 0) {
                parent.side = hft::Side::Buy;
                parent.limit_price = ask_price+DELTA;
                hft::FixedVector<hft::ChildOrder, 16> out_child_orders;
                sor.route_order(parent, out_child_orders);
            } else if (current_sign < 0) {
                parent.side = hft::Side::Sell;
                parent.limit_price = bid_price-DELTA;
                hft::FixedVector<hft::ChildOrder, 16> out_child_orders;
                sor.route_order(parent, out_child_orders);
            }
            
        }
        series.prev_sign = current_sign;
    }
}

}  // namespace trading::strategy
