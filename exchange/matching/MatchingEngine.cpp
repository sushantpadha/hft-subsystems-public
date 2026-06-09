#include "MatchingEngine.hpp"
#include "hft/endian.hpp"
#include "hft/timestamp.hpp"
#include<algorithm>
#include<cstring>

namespace exchange::matching {
    

void MatchingEngine::process_order(
    const hft::protocol::ouch42::EnterOrderMessage& order,
    MatchResult& out_result
) {
    // TODO(group2): Implement the price-time-priority matching engine.
    //
    // Required behaviour (see README §1, subsystem 6):
    //   1. Populate `out_accept` (an OUCH OrderAccepted 'A'): copy token/stock/
    //      side/shares/price across, assign a unique order_reference_number
    //      (use next_order_ref_), and set order_state. Remember the OUCH wire is
    //      big-endian — use hft::common::swap32/swap64 when reading/writing.
    //   2. Walk the resting book on the opposite side (`bids_` / `asks_`) and
    //      match while the incoming order crosses, honouring PRICE then TIME
    //      priority. Decrement filled quantity; remove fully-filled resting
    //      orders.
    //   3. Rest any unfilled remainder on this order's own side of the book.
    //   4. If anything matched, populate `out_exec` (OUCH OrderExecuted 'E')
    //      with executed_shares / executed_price and a unique match_number
    //      (use next_match_id_). If nothing matched, set
    //      `out_exec.message_type = 0` so the gateway knows not to send it.
    //
    // Stretch (README §6.9): IOC/FOK/post-only/market orders, iceberg/hidden,
    // self-trade prevention, pro-rata matching.

// struct LimitOrder {
//     char user_order_token[14];
//     uint32_t shares;
//     uint32_t price;
//     char buy_sell_indicator;
// };
    out_result.clear();

    uint32_t curr_price = hft::common::swap32(order.price);
    uint32_t curr_qty = hft::common::swap32(order.shares);
    char side = order.buy_sell_indicator;
    
    if(side == 'B'){
        //loop through asks_

        while(!asks_.empty()){
            if(asks_[0].price > curr_price) break;
            
            uint32_t fill_qty = std::min(curr_qty,asks_[0].shares);
            hft::protocol::ouch42::OrderExecutedMessage curr_exec{};

            curr_exec.message_type = 'E';
            curr_exec.executed_shares = hft::common::swap32(fill_qty);
            curr_exec.executed_price = hft::common::swap32(asks_[0].price);
            curr_exec.match_number = hft::common::swap64(next_match_id_++);
            curr_exec.liquidity_flag = 'R';

            std::memcpy(curr_exec.user_order_token,order.user_order_token,14);
            out_result.executions.push_back(curr_exec);

            curr_qty -= fill_qty;
            
            if(asks_[0].shares > fill_qty){
                asks_[0].shares -= fill_qty;
                break;
            }

            asks_.erase(0);
            if(curr_qty == 0) break;
        }

        if(curr_qty > 0){
            LimitOrder new_ord{};
            std::memcpy(new_ord.user_order_token,order.user_order_token,14);
            new_ord.shares = curr_qty;
            new_ord.price = curr_price;
            new_ord.buy_sell_indicator = side;

            size_t pos = 0;

            for(size_t i = 0; i < bids_.size(); i++){
                if(bids_[i].price < curr_price) break;
                pos = i+1;
            }

            if(pos == bids_.size()) bids_.push_back(new_ord);
            else bids_.insert(pos,new_ord);
        }
    }

    else{
        //loop through bids_

        while(!bids_.empty()){
            if(bids_[0].price < curr_price) break;
            
            uint32_t fill_qty = std::min(curr_qty,bids_[0].shares);
            hft::protocol::ouch42::OrderExecutedMessage curr_exec{};

            curr_exec.message_type = 'E';
            curr_exec.executed_shares = hft::common::swap32(fill_qty);
            curr_exec.executed_price = hft::common::swap32(bids_[0].price);
            curr_exec.match_number = hft::common::swap64(next_match_id_++);
            curr_exec.liquidity_flag = 'R';

            std::memcpy(curr_exec.user_order_token,order.user_order_token,14);
            out_result.executions.push_back(curr_exec);

            curr_qty -= fill_qty;
            
            if(bids_[0].shares > fill_qty){
                bids_[0].shares -= fill_qty;
                break;
            }

            bids_.erase(0);
            if(curr_qty == 0) break;
        }

        if(curr_qty > 0){
            LimitOrder new_ord{};
            std::memcpy(new_ord.user_order_token,order.user_order_token,14);
            new_ord.shares = curr_qty;
            new_ord.price = curr_price;
            new_ord.buy_sell_indicator = side;

            size_t pos = 0;

            for(size_t i = 0; i < asks_.size(); i++){
                if(asks_[i].price > curr_price) break;
                pos = i+1;
            }

            if(pos == asks_.size()) asks_.push_back(new_ord);
            else asks_.insert(pos,new_ord);
        }
    }

    hft::protocol::ouch42::OrderAcceptedMessage acc{};
    acc.buy_sell_indicator = side;
    acc.message_type = 'A';
    std::memcpy(acc.user_order_token,order.user_order_token,14);
    acc.shares = order.shares;
    std::memcpy(acc.stock,order.stock,8);
    acc.price = order.price;
    acc.timestamp = hft::now().nanos_since_epoch;
    acc.order_state = 'L';
    acc.order_reference_number = hft::common::swap64(next_order_ref_++);

    out_result.accepted = acc;
}

}  // namespace exchange::matching
