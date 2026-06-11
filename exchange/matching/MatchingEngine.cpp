#include "MatchingEngine.hpp"
#include "hft/endian.hpp"
#include "hft/timestamp.hpp"
#include "hft/types.hpp"
#include<algorithm>
#include<cstring>

namespace exchange::matching {

uint64_t symbol_int(const char* stock){
    uint64_t key;
    std::memcpy(&key,stock,8);
    return key;
}

uint64_t mix(uint64_t k){
    k ^= k >> 32;
    return (k * 0x9E3779B97F4A7C15ull) >> 32; 
}

auto key_val(const std::string& s){
    char buff[8];
    memset(buff,' ',8);
    
    std::memcpy(buff,s.data(),std::min(s.size(),(size_t)8));
    return mix(symbol_int(buff));
}

size_t MatchingEngine::find_sym(uint64_t key){
    size_t pos = key & mask;
    while(keys_[pos] != 0){
        if(keys_[pos] == key) return pos; 
        pos = (pos+1) & mask;
    }

    return -1;
}

void MatchingEngine::insert(uint64_t key){
    size_t idx = key & mask;
    while(keys_[idx] != 0) idx = (idx+1) & mask;

    keys_[idx] = key;
}

MatchingEngine::MatchingEngine(const std::vector<std::string>& symbols){
    for(auto& sym : symbols){
        auto key = key_val(sym);
        insert(key);
    }
}

void MatchingEngine::do_enter(hft::Side S, 
                hft::OrderId ref, 
                hft::Price P, 
                hft::Quantity Q, 
                const char* token, 
                size_t book_idx,
                hft::OrderBook<N>& book, 
                MatchResult& out_result){
    
    auto qty_left = Q;
    auto limit_price = P;

    if(S == hft::Side::Sell){
        while(qty_left > 0){
            hft::BBO b = book.get_bbo();

            if(b.bid_size == 0 || limit_price > b.bid_price) break;

            hft::OrderId curr = book.front_order_id(hft::Side::Buy);
            hft::ExecutionFill fill = book.execute_order(curr,qty_left);

            Fill exec{};
            exec.order_reference_number = ref;
            exec.shares = fill.qty;
            exec.price = fill.price;
            exec.match_id = next_match_id_++;
            exec.role = hft::LiquidityRole::Taker;
            std::memcpy(exec.user_order_token.data(),token,14);
            
            out_result.executions.push_back(exec);
            qty_left -= fill.qty;
        }

        if(qty_left > 0){
            book.add_order(S,ref,limit_price,qty_left);
            token_to_id_[std::string(token,14)] = {ref,book_idx,S};
        }

        Accept a{};
        std::memcpy(a.user_order_token.data(),token,14);
        a.order_reference_number = ref;
        a.buy_sell_indicator = S;
        a.price = P;
        a.order_quantity = Q;
        out_result.accepted = a;
        return;
    }
    
    while(qty_left > 0){
        hft::BBO b = book.get_bbo();

        if(b.ask_size == 0 || limit_price < b.ask_price) break;

        hft::OrderId curr = book.front_order_id(hft::Side::Sell);
        hft::ExecutionFill fill = book.execute_order(curr, qty_left);

        Fill exec{};
        exec.order_reference_number = ref;
        exec.shares = fill.qty;
        exec.price = fill.price;
        exec.match_id = next_match_id_++;
        exec.role = hft::LiquidityRole::Taker;
        std::memcpy(exec.user_order_token.data(),token,14); 

        out_result.executions.push_back(exec);

        qty_left -= fill.qty;
    }

    if(qty_left > 0){
        book.add_order(S,ref,limit_price,qty_left);
        token_to_id_[std::string(token,14)] = {ref,book_idx,S};
    }

    Accept a{};
    std::memcpy(a.user_order_token.data(),token,14);
    a.order_reference_number = ref;
    a.buy_sell_indicator = S;
    a.price = P;
    a.order_quantity = Q;
    out_result.accepted = a;
    return;
}

void MatchingEngine::do_cancel(const char* token, 
                hft::Quantity cancel_qty, 
                MatchResult& out_result){
    auto it = token_to_id_.find(std::string(token,14));

    if(it == token_to_id_.end()) return;

    OrderRef ref = it->second;
    auto& book = books_[ref.book_idx];

    bool ok = book.cancel_order(ref.id);
    if(!ok) return;
    token_to_id_.erase(it);

    Cancel c{};
    std::memcpy(c.user_order_token.data(),token,14);
    c.order_reference_number = ref.id;
    c.canceled_shares = cancel_qty;
    out_result.cancelled = c; 
}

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
    auto idx = find_sym(mix(symbol_int(order.stock)));
    auto ref = next_order_ref_++;
    do_enter(to_side(order.buy_sell_indicator),
            ref,
            to_price(order.price),
            hft::common::swap32(order.shares),
            order.user_order_token,
            idx,
            books_[idx],
            out_result);
}

void MatchingEngine::process_cancel_order(const hft::protocol::ouch42::CancelOrderMessage& order, MatchResult& out_result){
    out_result.clear();
    do_cancel(order.user_order_token,hft::common::swap32(order.shares),out_result);
}

}  // namespace exchange::matching
