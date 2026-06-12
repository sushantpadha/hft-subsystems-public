#include "SmartOrderRouter.hpp"

#include <cstring>
#include <iostream>
#include <string_view>

#include "hft/endian.hpp"

namespace trading::sor {

namespace {

const char* side_name(hft::Side side) {
    return side == hft::Side::Buy ? "BUY" : "SELL";
}

const char* send_status_name(hft::SendStatus status) {
    switch (status) {
        case hft::SendStatus::Sent:         return "Sent";
        case hft::SendStatus::QueueFull:    return "QueueFull";
        case hft::SendStatus::Disconnected: return "Disconnected";
    }
    return "Unknown";
}

std::string_view token_view(const char token[14]) {
    return {token, 14};
}

// ChildOrderId to OrderToken
hft::OrderToken make_token(hft::ChildOrderId id) {
    char buf[15]{};
    std::snprintf(buf, sizeof(buf), "%014llu", static_cast<unsigned long long>(id));
    hft::OrderToken tok{};
    std::memcpy(tok.data(), buf, 14);
    return tok;
}

// raw char[14] to OrderToken
hft::OrderToken token_from_msg(const char raw[14]) {
    hft::OrderToken tok{};
    std::memcpy(tok.data(), raw, 14);
    return tok;
}

} // namespace

// ---------------------------------------------------------------------------

void SmartOrderRouter::route_order(
    const hft::ParentOrder& parent,
    hft::FixedVector<hft::ChildOrder, 16>& out_child_orders
) {
    std::cout << "[sor] parent order: venue=" << static_cast<int>(parent.venue_id)
              << " side=" << side_name(parent.side)
              << " qty=" << parent.qty
              << " limit=" << parent.limit_price / 10000.0
              << " symbol=" << std::string_view(parent.symbol.data(), parent.symbol.size())
              << "\n";

    hft::ChildOrder child_order;
    child_order.price    = parent.limit_price;
    child_order.quantity = parent.qty;
    child_order.side     = parent.side;
    child_order.symbol   = parent.symbol;
    child_order.tif      = parent.tif;
    child_order.venue_id = parent.venue_id;
    child_order.child_id = next_token_id_++;

    std::cout << "[sor] child order: id=" << child_order.child_id
              << " venue=" << static_cast<int>(child_order.venue_id)
              << " side=" << side_name(child_order.side)
              << " qty=" << child_order.quantity
              << " price=" << child_order.price / 10000.0
              << "\n";

    bool sent = false;
    for (size_t i = 0; i < venue_details_.size(); i++) {
        if (venue_details_[i].id == parent.venue_id) {
            auto result = venue_details_[i].client->send(child_order);
            std::cout << "[sor] venue send: venue=" << static_cast<int>(venue_details_[i].id)
                      << " name=" << (venue_details_[i].name ? venue_details_[i].name : "")
                      << " status=" << send_status_name(result.status)
                      << "\n";
            sent = true;
            break;
        }
    }
    if (!sent) {
        std::cerr << "[sor] no venue found for parent venue="
                  << static_cast<int>(parent.venue_id) << "\n";
        return;
    }

    out_child_orders.push_back(child_order);

    const hft::OrderToken tok = make_token(child_order.child_id);
    std::scoped_lock lock{lock_reference};
    pending_orders_[tok] = std::move(child_order);
}

void SmartOrderRouter::route_order(
    const hft::CancelOrder& parent,
    hft::FixedVector<hft::CancelOrder, 16>& out_child_orders
) {
    std::cout << "[sor] cancel request: venue=" << static_cast<int>(parent.venue_id)
              << " order=" << parent.cancel_order
              << " shares=" << parent.shares
              << "\n";
    bool sent = false;
    for (size_t i = 0; i < venue_details_.size(); i++) {
        if (venue_details_[i].id == parent.venue_id) {
            auto result = venue_details_[i].client->send(parent);
            std::cout << "[sor] cancel send: venue=" << static_cast<int>(venue_details_[i].id)
                      << " name=" << (venue_details_[i].name ? venue_details_[i].name : "")
                      << " status=" << send_status_name(result.status)
                      << "\n";
            sent = true;
            break;
        }
    }
    if (!sent)
        std::cerr << "[sor] no venue found for cancel venue="
                  << static_cast<int>(parent.venue_id) << "\n";
    out_child_orders.push_back(parent);
}

// ---------------------------------------------------------------------------

void SmartOrderRouter::add_venue(hft::IVenueClient* venue) {
    if (!venues_.full()) {
        venues_.push_back(venue);
        std::cout << "[sor] added venue client ptr=" << venue << "\n";
    }
}

void SmartOrderRouter::add_venue_details(hft::FixedVector<hft::VenueDetails, 8>& venue_details) {
    venue_details_ = venue_details;
    std::cout << "[sor] venue details replaced count=" << venue_details_.size() << "\n";
}

// ---------------------------------------------------------------------------

void SmartOrderRouter::on_order_accepted(const hft::protocol::ouch42::OrderAcceptedMessage& msg) {
    const hft::OrderReferenceNumber orn = hft::common::swap64(msg.order_reference_number);
    std::cout << "[sor] accepted: token=" << token_view(msg.user_order_token)
              << " qty=" << hft::common::swap32(msg.shares)
              << " price=" << hft::common::swap32(msg.price) / 10000.0
              << " orn=" << orn
              << "\n";
    total_orders_.fetch_add(hft::common::swap32(msg.shares), std::memory_order_relaxed);

    const hft::OrderToken tok = token_from_msg(msg.user_order_token);
    std::scoped_lock lock{lock_reference};
    auto it = pending_orders_.find(tok);
    if (it != pending_orders_.end()) {
        parent_to_child_[orn] = std::move(it->second);
        token_to_orn_[tok]    = orn;
        orn_to_token_[orn]    = tok;
        pending_orders_.erase(it);
    } else {
        std::cerr << "[sor] accepted: token not in pending (already accepted?)\n";
    }
}

void SmartOrderRouter::on_order_executed(const hft::protocol::ouch42::OrderExecutedMessage& msg) {
    total_fills_.fetch_add(hft::common::swap32(msg.executed_shares), std::memory_order_relaxed);

    const hft::OrderToken tok = token_from_msg(msg.user_order_token);
    std::scoped_lock lock{lock_reference};
    // slippage: limit price lives in parent_to_child_ (via token to orn map)
    auto orn_it = token_to_orn_.find(tok);
    if (orn_it != token_to_orn_.end()) {
        auto order_it = parent_to_child_.find(orn_it->second);
        if (order_it != parent_to_child_.end()) {
            total_slip_.fetch_add(
                static_cast<int>(order_it->second.price) - static_cast<int>(hft::common::swap32(msg.executed_price)),
                std::memory_order_relaxed);
        }
    }
    // ! do NOT erase from parent_to_child_ / token_to_orn_ / orn_to_token_ here
    // ! SE calls lookup_and_claim after this callback fires
    std::cout << "[sor] executed: token=" << token_view(msg.user_order_token)
              << " qty=" << hft::common::swap32(msg.executed_shares)
              << " price=" << hft::common::swap32(msg.executed_price) / 10000.0
              << " match=" << hft::common::swap64(msg.match_number)
              << " total_fills=" << total_fills_.load()
              << "\n";
}

void SmartOrderRouter::on_order_cancelled(const hft::protocol::ouch42::OrderCancelledMessage& msg) {
    total_orders_.fetch_sub(hft::common::swap32(msg.canceled_shares));
    std::cout << "[sor] cancelled: token=" << token_view(msg.user_order_token)
              << " qty=" << hft::common::swap32(msg.canceled_shares)
              << " reason=" << msg.cancel_reason
              << "\n";

    const hft::OrderToken tok = token_from_msg(msg.user_order_token);
    std::scoped_lock lock{lock_reference};
    auto orn_it = token_to_orn_.find(tok);
    if (orn_it != token_to_orn_.end()) {
        orn_to_token_.erase(orn_it->second);
        parent_to_child_.erase(orn_it->second);
        token_to_orn_.erase(orn_it);
    }
}

void SmartOrderRouter::on_order_rejected(const hft::protocol::ouch42::OrderRejectedMessage& msg) {
    std::cout << "[sor] rejected: token=" << token_view(msg.user_order_token)
              << " reason=" << msg.reject_reason
              << "\n";

    // rejected before accept — still in pending, never reached parent_to_child_
    const hft::OrderToken tok = token_from_msg(msg.user_order_token);
    std::scoped_lock lock{lock_reference};
    pending_orders_.erase(tok);
}

// ---------------------------------------------------------------------------

// helpers for SE to claim orders

std::optional<hft::ChildOrder> SmartOrderRouter::lookup_and_claim(hft::OrderReferenceNumber orn) {
    std::scoped_lock lock{lock_reference};
    auto it = parent_to_child_.find(orn);
    if (it == parent_to_child_.end())
        return std::nullopt;
    hft::ChildOrder order = std::move(it->second);
    parent_to_child_.erase(it);
    auto tok_it = orn_to_token_.find(orn);
    if (tok_it != orn_to_token_.end()) {
        token_to_orn_.erase(tok_it->second);
        orn_to_token_.erase(tok_it);
    } else {
        std::cerr << "[sor] lookup_and_claim: orn_to_token_ missing entry for orn=" << orn << " (invariant broken)\n";
    }
    return order;
}

std::optional<hft::OrderReferenceNumber> SmartOrderRouter::get_orn_for_token(const hft::OrderToken& token) {
    std::scoped_lock lock{lock_reference};
    auto it = token_to_orn_.find(token);
    if (it == token_to_orn_.end())
        return std::nullopt;
    return it->second;
}

// ---------------------------------------------------------------------------

int SmartOrderRouter::get_fills() {
    return total_fills_.load();
}

double SmartOrderRouter::get_fill_rate() {
    return static_cast<double>(total_fills_.load()) / total_orders_.load();
}

double SmartOrderRouter::get_average_slip() {
    return static_cast<double>(total_slip_.load()) / total_orders_.load();
}

}  // namespace trading::sor
