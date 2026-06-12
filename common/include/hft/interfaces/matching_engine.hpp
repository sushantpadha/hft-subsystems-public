#pragma once

#include <optional>

#include "hft/ouch_42.hpp"
#include "hft/fixed_vector.hpp"
#include "hft/types.hpp"
#include "hft/timestamp.hpp"

struct Accept {
    hft::OrderToken user_order_token;
    hft::OrderId order_reference_number;
    uint16_t stock_locate;
    hft::Side buy_sell_indicator;
    hft::Symbol symbol;
    hft::Price price;
    hft::Quantity order_quantity;     
    hft::Quantity display_quantity;   
    hft::TimeInForce tif;                 
    bool is_displayed;        
    hft::Quantity minimum_quantity;
    hft::Capacity capacity;     
    hft::Timestamp timestamp;      
};

struct Fill {
    hft::OrderToken user_order_token;
    hft::OrderId order_reference_number;
    uint16_t stock_locate;
    hft::Quantity shares;
    hft::Price price;
    hft::LiquidityRole role;
    uint64_t match_id;
    bool at_display_price;  
    hft::Timestamp timestamp;
    hft::ConnId conn_id; 
};

struct Cancel {
    hft::OrderToken user_order_token;
    hft::OrderId order_reference_number;
    uint16_t stock_locate;
    hft::Quantity canceled_shares;
    hft::CancelReason reason;
    hft::Timestamp timestamp; 
};

struct Reject {
    hft::OrderToken user_order_token;
    hft::RejectReason reason;
    hft::Timestamp timestamp; 
};

struct MatchResult {
    std::optional<Accept> accepted{};
    std::optional<Cancel> cancelled{};
    std::optional<Reject> rejected{};
    hft::FixedVector<Fill, 64> executions{};

    void clear() noexcept {
        accepted.reset();
        cancelled.reset();
        executions.clear();
    }
};

namespace hft {

class IMatchingEngine {
public:
    virtual ~IMatchingEngine() = default;
    
    virtual void process_order(
        const protocol::ouch42::EnterOrderMessage& order,
        hft::ConnId conn_id,
        hft::SeqNo seq,
        MatchResult& out_result
    ) = 0;

    virtual void process_cancel_order(
        const protocol::ouch42::CancelOrderMessage& order,
        hft::ConnId conn_id,
        hft::SeqNo seq,
        MatchResult& out_result
    ) = 0;
};

}  // namespace hft
