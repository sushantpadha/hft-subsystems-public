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
    std::array<ArbState, MAX_BOOKS> st_{};
    std::array<hft::BookUpdate, MAX_BOOKS> latest_updates_{};
    
    static constexpr int PERSIST_MIN = 2; // number of consecutive updates to confirm dislocation
    static constexpr uint32_t SIZE_MIN = 5; // minimum size on both sides to consider for trading

public:
    CrossVenueStrategy(const SEContext& ctx) : ctx_(ctx) {}
    void set_router(hft::ISmartOrderRouter* r) override { router_ = r; }
    void on_update(const hft::BookUpdate& u) override;
};

}  // namespace trading::strategy