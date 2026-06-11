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
public:
    CrossVenueStrategy(const SEContext& ctx) : ctx_(ctx) {}
    void set_router(hft::ISmartOrderRouter* r) override { router_ = r; }
    void on_update(const hft::BookUpdate& u) override;
};

}  // namespace trading::strategy
