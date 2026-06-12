#pragma once
#include <atomic>
#include <mutex>
#include <optional>
#include <unordered_map>
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/venue.hpp"
#include "hft/interfaces/execution_listener.hpp"

namespace trading::sor {

class SmartOrderRouter : public hft::ISmartOrderRouter, public hft::IExecutionListener {
private:
    std::mutex lock_reference;
    std::atomic<int> total_slip_, total_orders_, total_fills_;
    hft::FixedVector<hft::IVenueClient*, 8> venues_;
    hft::FixedVector<hft::VenueDetails, 8> &venue_details_;
    uint64_t next_token_id_{100000};

    std::unordered_map<hft::OrderToken,           hft::ChildOrder>           pending_orders_;  // pre-accept
    std::unordered_map<hft::OrderReferenceNumber,  hft::ChildOrder>           parent_to_child_; // post-accept
    std::unordered_map<hft::OrderToken,           hft::OrderReferenceNumber> token_to_orn_;
    std::unordered_map<hft::OrderReferenceNumber,  hft::OrderToken>           orn_to_token_;

public:
    SmartOrderRouter( hft::FixedVector<hft::VenueDetails, 8> &venue_details): venue_details_(venue_details){

    }
    virtual ~SmartOrderRouter() = default;

    void add_venue(hft::IVenueClient* venue);
    void add_venue_details(hft::FixedVector<hft::VenueDetails, 8> &venue_details);

    std::optional<hft::ChildOrder> lookup_and_claim(hft::OrderReferenceNumber orn);
    std::optional<hft::OrderReferenceNumber> get_orn_for_token(const hft::OrderToken& token);

    void route_order(
        const hft::ParentOrder& parent,
        hft::FixedVector<hft::ChildOrder, 16>& out_child_orders
    ) override;
    void route_order(
        const hft::CancelOrder& parent,
        hft::FixedVector<hft::CancelOrder, 16>& out_child_orders
    );
    void on_order_accepted(
        const hft::protocol::ouch42::OrderAcceptedMessage& msg
    ) override;
    void on_order_executed(
        const hft::protocol::ouch42::OrderExecutedMessage& msg
    ) override;
    void on_order_cancelled(
        const hft::protocol::ouch42::OrderCancelledMessage& msg
    ) override;
    void on_order_rejected(
        const hft::protocol::ouch42::OrderRejectedMessage& msg
    ) override;

    int get_fills();
    double get_fill_rate();
    double get_average_slip();
};
}


 // namespace trading::sor
