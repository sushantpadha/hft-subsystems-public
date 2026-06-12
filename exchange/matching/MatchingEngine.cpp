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

bool MatchingEngine::do_enter(hft::Side S, 
                hft::OrderId ref, 
                hft::Price P, 
                hft::Quantity Q, 
                const char* token, 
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
        }

        Accept a{};
        std::memcpy(a.user_order_token.data(),token,14);
        a.order_reference_number = ref;
        a.buy_sell_indicator = S;
        a.price = P;
        a.order_quantity = Q;
        out_result.accepted = a;
        return qty_left > 0;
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
    }

    Accept a{};
    std::memcpy(a.user_order_token.data(),token,14);
    a.order_reference_number = ref;
    a.buy_sell_indicator = S;
    a.price = P;
    a.order_quantity = Q;
    out_result.accepted = a;
    return qty_left > 0;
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

    if(idx == static_cast<size_t>(-1)){
        Reject r{};
        std::memcpy(r.user_order_token.data(),order.user_order_token,14);
        r.reason = hft::RejectReason::UnknownOrder;
        r.timestamp = hft::now();
        out_result.rejected = r;
        return;
    }

    hft::Price p = to_price(order.price);

    if(p <= 0){
        Reject r{};
        std::memcpy(r.user_order_token.data(),order.user_order_token,14);
        r.reason = hft::RejectReason::BadPrice;
        r.timestamp = hft::now();
        out_result.rejected = r;
        return;

    }
    auto ref = next_order_ref_++;
    auto side = to_side(order.buy_sell_indicator);


    bool rested;
    {
        std::lock_guard<std::mutex> lk(book_locks_[idx].m);
        rested = do_enter(side,
                ref,
                to_price(order.price),
                hft::common::swap32(order.shares),
                order.user_order_token,
                books_[idx],
                out_result);
    }

    if(rested){
        std::lock_guard<std::mutex> lk(token_mtx_);
        token_to_id_[std::string(order.user_order_token,14)] = {ref,idx,side};
    }

    if(out_result.accepted) {
        std::memcpy(out_result.accepted->symbol.data(), order.stock, 8);
    }
}

void MatchingEngine::process_cancel_order(const hft::protocol::ouch42::CancelOrderMessage& order, MatchResult& out_result){
    out_result.clear();
    std::string key(order.user_order_token,14);

    OrderRef r;
    {
        std::lock_guard<std::mutex> lk(token_mtx_);
        auto it = token_to_id_.find(key);
        if(it == token_to_id_.end()) {
            Reject r{};
            std::memcpy(r.user_order_token.data(),order.user_order_token,14);
            r.reason = hft::RejectReason::UnknownOrder;
            r.timestamp = hft::now();
            out_result.rejected = r;
            return;

        }
        r = it->second;
    }

    bool ok;
    {
        std::lock_guard<std::mutex> lk(book_locks_[r.book_idx].m);
        ok = books_[r.book_idx].cancel_order(r.id);
    }

    if(!ok) return;

    {
        std::lock_guard<std::mutex> lk(token_mtx_);
        token_to_id_.erase(key);
    }

    Cancel c{};
    std::memcpy(c.user_order_token.data(),order.user_order_token,14);
    c.order_reference_number = r.id;
    c.canceled_shares = hft::common::swap32(order.shares);
    c.reason = hft::CancelReason::UserRequest;

    out_result.cancelled = c;
}

}  // namespace exchange::matching
