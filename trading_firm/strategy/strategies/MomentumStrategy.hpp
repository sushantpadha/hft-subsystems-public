#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"
#include "../SEContext.hpp"
#include <array>
#include <cstdint>

namespace trading::strategy {




class MomentumStrategy : public hft::IStrategy {
private:
    hft::Symbol known_[MAX_SYMBOLS];
    std::size_t symbol_count{0};
    const SEContext& ctx_;
    hft::ISmartOrderRouter* router_{nullptr};
    struct MomState { int8_t prev_sign{0}; bool in_pos{false}; };
    std::array<MomState, MAX_BOOKS> st_;
    static constexpr auto FLOW_MIN = 50;
    static constexpr auto DELTA = 1;
public:
    MomentumStrategy(const SEContext& ctx) : ctx_(ctx) {}
    void set_router(hft::ISmartOrderRouter* r) override { router_ = r; }
    void on_update(const hft::BookUpdate& u) override;
};

}  // namespace trading::strategy
