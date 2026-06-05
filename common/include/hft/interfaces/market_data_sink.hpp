#pragma once

#include "hft/event.hpp"

namespace hft {

class IMarketDataSink {
public:
    virtual ~IMarketDataSink() = default;
    virtual void on_book_update(const BookUpdate& book) = 0;
    virtual void on_bbo_update(const BboUpdate& bbo) = 0;
};

}  // namespace hft
