#include "SmartOrderRouter.hpp"
#include "hft/endian.hpp"
namespace trading::sor {

void SmartOrderRouter::route_order(
    const hft::ParentOrder& parent,
    hft::FixedVector<hft::ChildOrder, 16>& out_child_orders //! was EnterOrderMessage,8
) {
   
    //First convert each parent order to a child order and send it to appropriate venue
    hft::ChildOrder child_order;
    child_order.price = parent.limit_price;
    child_order.quantity =parent.qty;
    child_order.side = parent.side;
    child_order.symbol = parent.symbol;
    child_order.tif = parent.tif;
    child_order.venue_id = parent.venue_id;
    child_order.child_id =next_token_id_++;


    for(size_t i =0;i<venue_details_.size();i++){
        if(venue_details_[i].id==parent.venue_id){
            venue_details_[i].client->send(child_order);
            break;
        }
    }
    out_child_orders.push_back(child_order);    
    char token_buf[24];
    std::snprintf(token_buf, sizeof(token_buf), "%014llu",
    static_cast<unsigned long long>(child_order.child_id));
    reference_to_price[std::string(token_buf)] = child_order.price;

}


void SmartOrderRouter::route_order(
    const hft::CancelOrder& parent,
    hft::FixedVector<hft::CancelOrder, 16>& out_child_orders //! was EnterOrderMessage,8
) {
    
    //First convert each parent order to a child order and send it to appropriate venue
    for(size_t i =0;i<venue_details_.size();i++){
        if(venue_details_[i].id==parent.venue_id){
            venue_details_[i].client->send(parent);
            break;
        }
    }
    out_child_orders.push_back(parent);


   
}


void SmartOrderRouter::route_order(
    const hft::ReplaceOrder& parent,
    hft::FixedVector<hft::ReplaceOrder, 16>& out_child_orders){
        for(size_t i =0;i<venue_details_.size();i++){
        if(venue_details_[i].id==parent.venue_id){
            venue_details_[i].client->send(parent);
            break;
        }
    }
    out_child_orders.push_back(parent);


}


void SmartOrderRouter::add_venue(hft::IVenueClient* venue) {
    if (!venues_.full()) {
            venues_.push_back(venue);
    }
}
void SmartOrderRouter::add_venue_details(hft::FixedVector<hft::VenueDetails, 8> &venue_details){
        venue_details_ = venue_details;
}

void SmartOrderRouter::on_order_accepted(const hft::protocol::ouch42::OrderAcceptedMessage& msg){
     total_orders_.fetch_add(msg.minimum_quantity,std::memory_order_relaxed);
}
   void SmartOrderRouter::on_order_executed(const hft::protocol::ouch42::OrderExecutedMessage& msg)
{
     total_fills_.fetch_add(hft::common::swap32(msg.executed_shares), std::memory_order_relaxed);
     uint32_t actual_price = reference_to_price[std::string(msg.user_order_token)];
     total_slip_.fetch_add(actual_price-msg.executed_price);

}

void SmartOrderRouter::on_order_rejected(const hft::protocol::ouch42::OrderRejectedMessage& msg){
    
}
void SmartOrderRouter::on_order_cancelled(const hft::protocol::ouch42::OrderCancelledMessage& msg)
{
    total_orders_.fetch_sub(msg.canceled_shares);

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

void SmartOrderRouter::on_order_accepted(
    const hft::protocol::ouch42::OrderAcceptedMessage& msg
) {(void)msg;}

void SmartOrderRouter::on_order_executed(
    const hft::protocol::ouch42::OrderExecutedMessage& msg
) {(void)msg;}

void SmartOrderRouter::on_order_cancelled(
    const hft::protocol::ouch42::OrderCancelledMessage& msg
) {(void)msg;}

void SmartOrderRouter::on_order_rejected(
    const hft::protocol::ouch42::OrderRejectedMessage& msg
) {(void)msg;}


}  // namespace trading::sor
