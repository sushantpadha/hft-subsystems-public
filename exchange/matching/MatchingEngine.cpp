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
                size_t book_idx,
                hft::ConnId conn_id,
                hft::SeqNo seq,
                hft::OrderBook<N>& book, 
                MatchResult& out_result){
    
    auto qty_left = Q;
    auto limit_price = P;

    uint64_t fill_idx = 0;

    if(S == hft::Side::Sell){
        while(qty_left > 0){
            hft::BBO b = book.get_bbo();

            if(b.bid_size == 0 || limit_price > b.bid_price) break;

            hft::OrderId curr = book.front_order_id(hft::Side::Buy);

            hft::ConnId rconn = 0;
            hft::OrderToken rtok{};

            if(auto it = id_to_owner_.find(curr); it != id_to_owner_.end()){
                rconn = it->second.conn;
                rtok = it->second.token;
            }

            hft::ExecutionFill fill = book.execute_order(curr,qty_left);
            uint64_t mid = (seq << 20) | fill_idx++;

            Fill Taker{};
            Taker.order_reference_number = ref;
            Taker.shares = fill.qty;
            Taker.price = fill.price;
            Taker.conn_id = conn_id;
            Taker.match_id = mid;
            Taker.at_display_price = true;
            Taker.timestamp = hft::now();
            Taker.role = hft::LiquidityRole::Taker;
            std::memcpy(Taker.user_order_token.data(),token,14);
            
            out_result.executions.push_back(Taker);

            Fill Maker{};
            Maker.order_reference_number = curr;
            Maker.shares = fill.qty;
            Maker.price = fill.price;
            Maker.match_id = mid;
            Maker.role = hft::LiquidityRole::Maker;
            Maker.conn_id = rconn;
            Maker.user_order_token = rtok;
            Maker.at_display_price = true;
            Maker.timestamp = hft::now();

            out_result.executions.push_back(Maker);
            qty_left -= fill.qty;

            if(book.front_order_id(hft::Side::Buy) != curr){
                token_to_id_.erase(std::string(rtok.data(),14));
                id_to_owner_.erase(curr);
            }

            else{
                auto it = id_to_owner_.find(curr);
                if(it != id_to_owner_.end()) it->second.remaining -= fill.qty;
            }
        }

        if(qty_left > 0){
            book.add_order(S,ref,limit_price,qty_left);
            token_to_id_[std::string(token,14)] = {ref, book_idx, S};
            hft::OrderToken tok{}; std::memcpy(tok.data(),token,14);
            id_to_owner_[ref] = {conn_id, tok, qty_left};
        }

        Accept a{};
        std::memcpy(a.user_order_token.data(),token,14);
        a.timestamp = hft::now();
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

        hft::ConnId rconn = 0;
        hft::OrderToken rtok{};

        if(auto it = id_to_owner_.find(curr); it != id_to_owner_.end()){
            rconn = it->second.conn;
            rtok = it->second.token;
        }

        hft::ExecutionFill fill = book.execute_order(curr,qty_left);
        uint64_t mid = (seq << 20) | fill_idx++;

        Fill Taker{};
        Taker.order_reference_number = ref;
        Taker.shares = fill.qty;
        Taker.price = fill.price;
        Taker.conn_id = conn_id;
        Taker.match_id = mid;
        Taker.at_display_price = true;
        Taker.timestamp = hft::now();
        Taker.role = hft::LiquidityRole::Taker;
        std::memcpy(Taker.user_order_token.data(),token,14);
        
        out_result.executions.push_back(Taker);

        Fill Maker{};
        Maker.order_reference_number = curr;
        Maker.shares = fill.qty;
        Maker.price = fill.price;
        Maker.match_id = mid;
        Maker.role = hft::LiquidityRole::Maker;
        Maker.at_display_price = true;
        Maker.timestamp = hft::now();
        Maker.conn_id = rconn;
        Maker.user_order_token = rtok;

        out_result.executions.push_back(Maker);
        qty_left -= fill.qty;

        if(book.front_order_id(hft::Side::Sell) != curr){
            token_to_id_.erase(std::string(rtok.data(),14));
            id_to_owner_.erase(curr);
        }

        else{
            auto it = id_to_owner_.find(curr);

            if(it != id_to_owner_.end()){
                it->second.remaining -= fill.qty;
            }
        }
    }

    if(qty_left > 0){
        book.add_order(S,ref,limit_price,qty_left);
        token_to_id_[std::string(token,14)] = {ref, book_idx, S};
        hft::OrderToken tok{}; std::memcpy(tok.data(),token,14);
        id_to_owner_[ref] = {conn_id, tok,qty_left};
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
    hft::ConnId conn_id,
    hft::SeqNo seq,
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
    auto ref = static_cast<hft::OrderId>(seq);
    auto side = to_side(order.buy_sell_indicator);


    do_enter(side,
            ref,
            p,
            hft::common::swap32(order.shares),
            order.user_order_token,
            idx,
            conn_id,
            seq,
            books_[idx],
            out_result);
    
    if(out_result.accepted){
        std::memcpy(out_result.accepted->symbol.data(),order.stock,8);
        out_result.accepted->minimum_quantity = hft::common::swap32(order.minimum_quantity);
        out_result.accepted->is_displayed = (order.display == 'Y');
    }

    if(out_result.accepted) {
        std::memcpy(out_result.accepted->symbol.data(), order.stock, 8);
    }
}

void MatchingEngine::process_cancel_order(const hft::protocol::ouch42::CancelOrderMessage& order, 
                                         hft::ConnId conn_id,
                                         hft::SeqNo seq, 
                                         MatchResult& out_result){

    (void) conn_id;
    (void) seq;
    out_result.clear();
    std::string key(order.user_order_token,14);

    auto it = token_to_id_.find(key);

    if(it == token_to_id_.end()) {
        Reject r{};
        std::memcpy(r.user_order_token.data(),order.user_order_token,14);
        r.reason = hft::RejectReason::UnknownOrder;
        r.timestamp = hft::now();
        out_result.rejected = r;
        return;

    }

    OrderRef r = it->second;

    hft::Quantity rem = 0;

    auto it2 = id_to_owner_.find(r.id);

    if(it2 != id_to_owner_.end()) rem = it2->second.remaining;
    if(!books_[r.book_idx].cancel_order(r.id)) return;

    token_to_id_.erase(it);
    id_to_owner_.erase(r.id);

    Cancel c{};
    std::memcpy(c.user_order_token.data(),order.user_order_token,14);
    c.order_reference_number = r.id;
    c.canceled_shares = rem;
    c.reason = hft::CancelReason::UserRequest;
    c.timestamp = hft::now();

    out_result.cancelled = c;
}

}  // namespace exchange::matching
