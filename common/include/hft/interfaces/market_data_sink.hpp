#pragma once

#include "hft/event.hpp"

namespace hft {

class IMarketDataSink {
public:
    virtual ~IMarketDataSink() = default;

    virtual void on_book_update(const BookUpdate& update) = 0;
};

}  // namespace hft
