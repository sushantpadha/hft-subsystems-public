#include "SmartOrderRouter.hpp"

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
    

    for(int i =0;i<venue_details_.size();i++){
        if(venue_details_[i].id==parent.venue_id){
            venue_details_[i].client->send(child_order);
            break;
        }
    }
    out_child_orders.push_back(child_order);


   
}


void SmartOrderRouter::route_order(
    const hft::CancelOrder& parent,
    hft::FixedVector<hft::CancelOrder, 16>& out_child_orders //! was EnterOrderMessage,8
) {
    //First convert each parent order to a child order and send it to appropriate venue
    

    for(int i =0;i<venue_details_.size();i++){
        if(venue_details_[i].id==parent.venue_id){
            venue_details_[i].client->send(parent);
            break;
        }
    }
    out_child_orders.push_back(parent);

    
   
}

}  // namespace trading::sor
