#pragma once

#include<atomic>
#include<mutex> 
#include <unordered_map>
#include <string>
#include "hft/order_book.hpp"
#include "hft/types.hpp"
#include "hft/endian.hpp"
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
    static constexpr size_t N = 256;
    std::vector<uint64_t> keys_ = std::vector<uint64_t>(2048);

    struct alignas(64) PaddedMutex { std::mutex m; };
    std::vector<PaddedMutex> book_locks_ = std::vector<PaddedMutex>(2048);
    std::mutex token_mtx_;

    std::vector<hft::OrderBook<N>> books_ = std::vector<hft::OrderBook<N>>(2048);
    std::atomic<uint64_t> next_match_id_{1000000};
    std::atomic<uint64_t> next_order_ref_{500000};

    struct OrderRef{
        hft::OrderId id;
        std::size_t book_idx;
        hft::Side side;
    };

    std::unordered_map<std::string,OrderRef> token_to_id_;

    bool do_enter(hft::Side S,
                  hft::OrderId ref,
                  hft::Price P,
                  hft:: Quantity Q,
                  const char* token,
                  hft::OrderBook<N>& book,
                  MatchResult& out_result);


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


    hft::Side to_side(char c){
        return c == 'B' ? hft::Side::Buy : hft::Side::Sell;
    }

    hft::Price to_price(uint32_t p){
        return (hft::Price) hft::common::swap32(p);
    }

};

}  // namespace exchange::matching
