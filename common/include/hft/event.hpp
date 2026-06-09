#pragma once

#include <string_view>
#include <variant>

#include "hft/types.hpp"

namespace hft {

struct AddOrderEvent {
    OrderId order_id{};
    Symbol symbol{};
    Side side{};
    Price price{};
    Quantity quantity{};
};

struct CancelOrderEvent {
    OrderId order_id{};
    Quantity canceled_shares{};
};

struct ExecuteOrderEvent {
    OrderId order_id{};
    Quantity executed_shares{};
    Price execution_price{};
};

struct ReplaceOrderEvent {
    OrderId old_order_id{};
    OrderId new_order_id{};
    Price new_price{};
    Quantity new_quantity{};
};

struct BookUpdate {
    Symbol symbol{};
};

struct BboUpdate { // ! updated
    Symbol symbol{};
    Price bid_price{};
    Quantity bid_size{};
    Price ask_price{};
    Quantity ask_size{};
    VenueId venue_id{};   // which FeedHandler/venue published this
    bool is_stale{false}; // K=3 contiguous sequences not yet seen since last gap
    uint64_t recv_ns{0};  // nanosecond timestamp of packet receipt
};

struct MarketSnapshot {
    BboUpdate bbo;
};

struct OrderRequest {
    OrderId client_order_id{};
    Symbol symbol{};
    Side side{};
    Price price{};
    Quantity quantity{};
    TimeInForce tif{};
};

struct RiskVerdict {
    OrderId client_order_id{};
    VerdictKind kind{};
    std::string_view reason{};
};

struct FillReport {
    OrderId client_order_id{};
    Quantity filled_shares{};
    Price avg_price{};
};

using MarketEvent = std::variant<
    AddOrderEvent,
    CancelOrderEvent,
    ExecuteOrderEvent,
    ReplaceOrderEvent
>;

using SystemEvent = std::variant<
    AddOrderEvent,
    CancelOrderEvent,
    ExecuteOrderEvent,
    ReplaceOrderEvent,
    BookUpdate,
    BboUpdate,
    OrderRequest,
    RiskVerdict,
    FillReport
>;

}  // namespace hft
