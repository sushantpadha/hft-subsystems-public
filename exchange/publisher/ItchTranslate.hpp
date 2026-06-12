#pragma once
#include "hft/exchange_queue.hpp"
#include "hft/interfaces/matching_engine.hpp"
#include "hft/endian.hpp"

namespace exchange::publisher{

template<typename OutVec>
void translate_itch(const MatchResult& r,
                   hft::SeqNo seq,
                   OutVec& out
                ){
    for(const auto& f : r.executions){
        if(f.role != hft::LiquidityRole::Maker) continue;

        hft::protocol::itch50::OrderExecutedMessage e{};
        e.order_reference_number = hft::common::swap64(f.order_reference_number);
        e.executed_shares = hft::common::swap32(f.shares);
        e.match_number = hft::common::swap64(f.match_id);

        e.timestamp = hft::common::store_48_bit_ts(f.timestamp);

        out.push_back({seq,e});
    }
}

} //namespace exchange::publisher