#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"
#include "../SEContext.hpp"
#include <array>
#include <cstdint>

namespace trading::strategy {


class OrderBookImbalance : public hft::IStrategy {
private:
    const SEContext& ctx_;
    hft::ISmartOrderRouter* router_{nullptr};
    struct ImbalanceState { bool in_pos{false}; };
    std::array<ImbalanceState, MAX_BOOKS> st_;
    static constexpr auto DELTA = 100;
    static constexpr auto PERSISTENCE_THRESHOLD = 3;
    static constexpr auto FLOW_MIN = 10;
public:
    OrderBookImbalance(const SEContext& ctx) : ctx_(ctx) {}
    void set_router(hft::ISmartOrderRouter* r) override { router_ = r; }
    void on_update(const hft::BookUpdate& u) override;
};

}  // namespace trading::strategy
