#pragma once

#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/venue.hpp"
#include "hft/interfaces/execution_listener.hpp"

namespace trading::sor {

class SmartOrderRouter : public hft::ISmartOrderRouter, public hft::IExecutionListener {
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
};

}  // namespace trading::sor
