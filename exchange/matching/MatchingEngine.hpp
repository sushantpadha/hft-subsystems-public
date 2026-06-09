#pragma once

#include "hft/interfaces/matching_engine.hpp"
#include "hft/fixed_vector.hpp"
#include<optional>

namespace exchange::matching {

struct LimitOrder {
    char user_order_token[14];
    uint32_t shares;
    uint32_t price;
    char buy_sell_indicator;
};

class MatchingEngine : public hft::IMatchingEngine {
private:
    hft::FixedVector<LimitOrder, 1024> bids_;
    hft::FixedVector<LimitOrder, 1024> asks_;
    uint64_t next_match_id_{1000000};
    uint64_t next_order_ref_{500000};

public:
    virtual ~MatchingEngine() = default;

    void process_order(
        const hft::protocol::ouch42::EnterOrderMessage& order,
        MatchResult& out_result
    ) override;
};

}  // namespace exchange::matching
