#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"
#include "../SEContext.hpp"
#include <array>
#include <cstdint>

namespace trading::strategy {

class CrossVenueStrategy : public hft::IStrategy {
private:
    const SEContext& ctx_;
    hft::ISmartOrderRouter* router_{nullptr};

    struct ArbState { int persist_count{0}; bool in_pos{false}; };
    std::array<std::array<ArbState, MAX_VENUES>, MAX_BOOKS> st_{};
    std::array<hft::BookUpdate, MAX_BOOKS> latest_updates_{};
    
    static constexpr int PERSIST_MIN = 2; // number of consecutive updates to confirm dislocation
    static constexpr uint32_t SIZE_MIN = 5; // minimum size on both sides to consider for trading
    static constexpr uint64_t FRESHNESS_NS = 1000000; // 1 ms max age for the other venue's update to be considered valid

public:
    CrossVenueStrategy(const SEContext& ctx) : ctx_(ctx) {}
    void set_router(hft::ISmartOrderRouter* r) override { router_ = r; }
    void on_update(const hft::BookUpdate& u) override;
};

}  // namespace trading::strategy