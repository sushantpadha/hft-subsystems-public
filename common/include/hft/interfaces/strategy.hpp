#pragma once

#include "hft/event.hpp"
#include "hft/interfaces/smart_order_router.hpp"

namespace hft {

// SE holds a list of these; injects VenueState + SOR via on_update args
class IStrategy {
public:
    virtual ~IStrategy() = default;
    virtual void on_update(const BookUpdate &, ISmartOrderRouter &) = 0;
};

}  // namespace hft
