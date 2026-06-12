#include "SmartOrderRouter.hpp"

#include <iostream>
#include <string_view>

#include "hft/endian.hpp"
#include<mutex>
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
}

void SmartOrderRouter::route_order(
    const hft::ParentOrder& parent,
    hft::FixedVector<hft::ChildOrder, 16>& out_child_orders //! was EnterOrderMessage,8
) {
    std::cout << "[sor] parent order: venue=" << static_cast<int>(parent.venue_id)
              << " side=" << side_name(parent.side)
              << " qty=" << parent.qty
              << " limit=" << parent.limit_price / 10000.0
              << " symbol=" << std::string_view(parent.symbol.data(), parent.symbol.size())
              << "\n";

    //First convert each parent order to a child order and send it to appropriate venue
    hft::ChildOrder child_order;
    child_order.price = parent.limit_price;
    child_order.quantity =parent.qty;
    child_order.side = parent.side;
    child_order.symbol = parent.symbol;
    child_order.tif = parent.tif;
    child_order.venue_id = parent.venue_id;
    child_order.child_id =next_token_id_++;

    std::cout << "[sor] child order: id=" << child_order.child_id
              << " venue=" << static_cast<int>(child_order.venue_id)
              << " side=" << side_name(child_order.side)
              << " qty=" << child_order.quantity
              << " price=" << child_order.price / 10000.0
              << "\n";

    bool sent = false;
    for(size_t i =0;i<venue_details_.size();i++){
        if(venue_details_[i].id==parent.venue_id){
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
    char token_buf[24];
    std::snprintf(token_buf, sizeof(token_buf), "%014llu",
    static_cast<unsigned long long>(child_order.child_id));
   
    std::scoped_lock lock{lock_reference};
    reference_to_price[std::string(token_buf)] = child_order.price;

}


void SmartOrderRouter::route_order(
    const hft::CancelOrder& parent,
    hft::FixedVector<hft::CancelOrder, 16>& out_child_orders //! was EnterOrderMessage,8
) {
    std::cout << "[sor] cancel request: venue=" << static_cast<int>(parent.venue_id)
              << " order=" << parent.cancel_order
              << " shares=" << parent.shares
              << "\n";
    //First convert each parent order to a child order and send it to appropriate venue
    bool sent = false;
    for(size_t i =0;i<venue_details_.size();i++){
        if(venue_details_[i].id==parent.venue_id){
            auto result = venue_details_[i].client->send(parent);
            std::cout << "[sor] cancel send: venue=" << static_cast<int>(venue_details_[i].id)
                      << " name=" << (venue_details_[i].name ? venue_details_[i].name : "")
                      << " status=" << send_status_name(result.status)
                      << "\n";
            sent = true;
            break;
        }
    }
    if (!sent) {
        std::cerr << "[sor] no venue found for cancel venue="
                  << static_cast<int>(parent.venue_id) << "\n";
    }
    out_child_orders.push_back(parent);


   
}

void SmartOrderRouter::add_venue(hft::IVenueClient* venue) {
    if (!venues_.full()) {
            venues_.push_back(venue);
            std::cout << "[sor] added venue client ptr=" << venue << "\n";
    }
}
void SmartOrderRouter::add_venue_details(hft::FixedVector<hft::VenueDetails, 8> &venue_details){
        venue_details_ = venue_details;
        std::cout << "[sor] venue details replaced count=" << venue_details_.size() << "\n";
}

void SmartOrderRouter::on_order_accepted(const hft::protocol::ouch42::OrderAcceptedMessage& msg){
     std::cout << "[sor] execution accepted: token=" << token_view(msg.user_order_token)
               << " qty=" << hft::common::swap32(msg.shares)
               << " price=" << hft::common::swap32(msg.price) / 10000.0
               << " ref=" << hft::common::swap64(msg.order_reference_number)
               << "\n";
     total_orders_.fetch_add(hft::common::swap32(msg.shares),std::memory_order_relaxed);
}
   void SmartOrderRouter::on_order_executed(const hft::protocol::ouch42::OrderExecutedMessage& msg)
{
     total_fills_.fetch_add(hft::common::swap32(msg.executed_shares), std::memory_order_relaxed);
     std::scoped_lock lock(lock_reference);
     uint32_t actual_price = reference_to_price[std::string(msg.user_order_token, 14)];
     total_slip_.fetch_add((int)actual_price-(int)hft::common::swap32(msg.executed_price));
     std::cout << "[sor] execution fill: token=" << token_view(msg.user_order_token)
               << " qty=" << hft::common::swap32(msg.executed_shares)
               << " price=" << hft::common::swap32(msg.executed_price) / 10000.0
               << " match=" << hft::common::swap64(msg.match_number)
               << " total_fills=" << total_fills_.load()
               << "\n";

}

void SmartOrderRouter::on_order_rejected(const hft::protocol::ouch42::OrderRejectedMessage& msg){
    std::cout << "[sor] execution rejected: token=" << token_view(msg.user_order_token)
              << " reason=" << msg.reject_reason
              << "\n";
}
void SmartOrderRouter::on_order_cancelled(const hft::protocol::ouch42::OrderCancelledMessage& msg)
{
    total_orders_.fetch_sub(hft::common::swap32(msg.canceled_shares));
    std::cout << "[sor] execution cancelled: token=" << token_view(msg.user_order_token)
              << " qty=" << hft::common::swap32(msg.canceled_shares)
              << " reason=" << msg.cancel_reason
              << "\n";

}


int SmartOrderRouter::get_fills(){
    return total_fills_.load();
}  
double SmartOrderRouter::get_fill_rate(){
    return (double)total_fills_.load()/total_orders_.load();
}
double SmartOrderRouter::get_average_slip(){
    return (double)total_slip_.load()/total_orders_.load();
}


}  // namespace trading::sor
