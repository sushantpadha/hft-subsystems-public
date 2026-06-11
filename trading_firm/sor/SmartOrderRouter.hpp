#pragma once
#include<atomic>
#include<unordered_map>
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/venue.hpp"
#include "hft/interfaces/execution_listener.hpp"

namespace trading::sor {

class SmartOrderRouter : public hft::ISmartOrderRouter, public hft::IExecutionListener {
private:
    std::unordered_map<std::string, int32_t> reference_to_price;
    std::atomic<int> total_slip_, total_orders_, total_fills_;
    hft::FixedVector<hft::IVenueClient*, 8> venues_;
    hft::FixedVector<hft::VenueDetails, 8> &venue_details_;
    uint64_t next_token_id_{100000};
public:
    SmartOrderRouter( hft::FixedVector<hft::VenueDetails, 8> &venue_details): venue_details_(venue_details){

    }
    virtual ~SmartOrderRouter() = default;

    void add_venue(hft::IVenueClient* venue);
    void add_venue_details(hft::FixedVector<hft::VenueDetails, 8> &venue_details);
    void route_order(
        const hft::ParentOrder& parent,
        hft::FixedVector<hft::ChildOrder, 16>& out_child_orders //! was EnterOrderMessage,8 — wrong type
    ) override;
    void route_order(
        const hft::CancelOrder& parent,
        hft::FixedVector<hft::CancelOrder, 16>& out_child_orders //! was EnterOrderMessage,8 — wrong type
    ) override;
    void route_order(
        const hft::ReplaceOrder& parent,
        hft::FixedVector<hft::ReplaceOrder, 16>& out_child_orders //! was EnterOrderMessage,8 — wrong type
    ) override;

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
