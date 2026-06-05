#pragma once

#include "hft/interfaces/feed_handler.hpp"
#include "hft/interfaces/market_data_sink.hpp"
#include "hft/fixed_vector.hpp"
#include "hft/endian.hpp"
#include "hft/types.hpp"
#include "hft/itch_50.hpp"
#include <memory>

namespace trading::feed {

struct Order {
    uint64_t id;
    hft::Price price;
    hft::Quantity qty;
};

class PriceLevel {
public:
    hft::Price price;
    hft::FixedVector<Order, 128> orders;
    uint32_t total_qty{0};

    PriceLevel() : price{0} {}
    explicit PriceLevel(hft::Price p) : price(p) {}
};

class LimitOrderBook {
private:
    hft::FixedVector<PriceLevel, 512> bids;
    hft::FixedVector<PriceLevel, 512> asks;
    hft::Symbol symbol_;

public:
    LimitOrderBook() : symbol_{} {}
    explicit LimitOrderBook(hft::Symbol sym) : symbol_(sym) {}

    void add_order(hft::Side side, hft::OrderId order_id, hft::Price price, hft::Quantity qty);
    void execute_order(uint64_t order_id, hft::Quantity qty);
    hft::BboUpdate get_bbo() const;
};

class FeedHandler : public hft::IFeedHandler {
private:
    std::unique_ptr<hft::FixedVector<LimitOrderBook, 16>> books_;
    hft::IMarketDataSink& sink_;
    mutable hft::BboUpdate empty_bbo_{};

public:
    FeedHandler(hft::IMarketDataSink& sink);
    virtual ~FeedHandler() = default;

    void handle_packet(const char* data, size_t len) override;
    const hft::BboUpdate& get_bbo(const hft::Symbol& symbol) const override;
};

}  // namespace trading::feed
