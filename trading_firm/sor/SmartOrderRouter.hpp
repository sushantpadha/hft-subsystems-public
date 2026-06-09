#pragma once

#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/venue.hpp"

namespace trading::sor {

class SmartOrderRouter : public hft::ISmartOrderRouter {
private:
    hft::FixedVector<hft::IVenueClient*, 8> venues_;
    uint64_t next_token_id_{100000};

public:
    SmartOrderRouter() = default;
    virtual ~SmartOrderRouter() = default;

    void add_venue(hft::IVenueClient* venue) {
        if (!venues_.full()) {
            venues_.push_back(venue);
        }
    }

    void route_order(
        const hft::ParentOrder& parent,
        hft::FixedVector<hft::ChildOrder, 16>& out_child_orders //! was EnterOrderMessage,8 — wrong type
    ) override;
};

}  // namespace trading::sor
