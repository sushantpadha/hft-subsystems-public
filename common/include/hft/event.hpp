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
    OrderReferenceNumber exec_orn{};

    Symbol symbol{};
    Price bid_price{};
    Quantity bid_size{};
    Price ask_price{};
    Quantity ask_size{};

    Price last_trade_price{};
    Quantity last_trade_qty{}; // >0 if E, else ==0
    Side aggressor_side{}; // refers to incoming side if E else meaningless

    VenueId venue_id{};
    bool has_gap{false}; // sequence gap unrecovered (K=3 contiguous seqs not yet seen)
    uint64_t recv_ns{0}; // hft::now()
};

struct ChildOrder {
    OrderId child_id{};
    Symbol symbol{};
    Side side{};
    Price price{};
    Quantity quantity{};
    TimeInForce tif{};
    VenueId venue_id{};
};

struct CancelOrder{
    OrderId cancel_order{};
    VenueId venue_id{};
    uint32_t shares{};
};

struct ReplaceOrder{
    OrderId original_id{};
    VenueId venue_id{};
    OrderId new_id{};
    uint32_t shares{};
    uint32_t price{};
    uint32_t time_in_force{};
    char display{};
    uint32_t minimum_quantity{};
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

enum class SendStatus : uint8_t {
    Sent,
    QueueFull,
    Disconnected,
};

struct SendResult {
    SendStatus status{};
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
    OrderRequest,
    RiskVerdict,
    FillReport
>;

}  // namespace hft
