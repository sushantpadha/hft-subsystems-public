#pragma once

#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/venue.hpp"

namespace trading::sor {

class SmartOrderRouter : public hft::ISmartOrderRouter {
private:
    hft::FixedVector<hft::IVenueClient*, 8> venues_;
    hft::FixedVector<hft::VenueDetails, 8> &venue_details_;
    uint64_t next_token_id_{100000};

public:
    SmartOrderRouter( hft::FixedVector<hft::VenueDetails, 8> &venue_details): venue_details_(venue_details){

    }
    virtual ~SmartOrderRouter() = default;

    void add_venue(hft::IVenueClient* venue) {
        if (!venues_.full()) {
            venues_.push_back(venue);
        }
    }
    void add_venue_details(hft::FixedVector<hft::VenueDetails, 8> &venue_details){
        venue_details_ = venue_details;
    }

    void route_order(
        const hft::ParentOrder& parent,
        hft::FixedVector<hft::ChildOrder, 16>& out_child_orders //! was EnterOrderMessage,8 — wrong type
    ) override;

    void SmartOrderRouter::route_order(
    const hft::CancelOrder& parent,
    hft::FixedVector<hft::CancelOrder, 16>& out_child_orders //! was EnterOrderMessage,8
) ;
};

}  // namespace trading::sor
