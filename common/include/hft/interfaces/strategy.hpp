#pragma once

#include "hft/event.hpp"
#include "hft/interfaces/smart_order_router.hpp"

namespace hft {

// SE holds a list of these; must inject router! and optionally context!
class IStrategy {
public:
    virtual ~IStrategy() = default;

    // ! call at startup
    virtual void set_router(ISmartOrderRouter *router) = 0;

    virtual void on_update(const BookUpdate &) = 0;
};

}  // namespace hft
