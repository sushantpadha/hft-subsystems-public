#pragma once

#include "hft/interfaces/matching_engine.hpp"
#include "hft/fixed_vector.hpp"
#include<optional>
#include<vector>

namespace exchange::matching {

    struct LimitOrder {
    char user_order_token[14];
    uint32_t shares;
    uint32_t price;
    char buy_sell_indicator;
};

class MatchingEngine : public hft::IMatchingEngine {
private:
    const size_t symbols = 2048;
    const size_t mask = 2047;
    std::vector<uint64_t> keys_{symbols};

    std::vector<hft::FixedVector<LimitOrder, 512>> bids{symbols};
    std::vector<hft::FixedVector<LimitOrder, 512>> asks{symbols};
    uint64_t next_match_id_{1000000};
    uint64_t next_order_ref_{500000};

public:
    virtual ~MatchingEngine() = default;

    explicit MatchingEngine(const std::vector<std::string>& symbols);

    void insert(uint64_t key);
    size_t find_sym(uint64_t key);
    void process_order(
        const hft::protocol::ouch42::EnterOrderMessage& order,
        MatchResult& out_result
    ) override;

    void process_cancel_order(
        const hft::protocol::ouch42::CancelOrderMessage& order,
        MatchResult& out_result
    ) override;

    void process_replace_order(
        const hft::protocol::ouch42::ReplaceOrderMessage& order,
        MatchResult& out_result
    ) override;

};

}  // namespace exchange::matching
