#pragma once

#include "hft/event.hpp"

namespace hft {

struct MarketSnapshot {
    BboUpdate bbo{};
};

class IRiskRule {
public:
    virtual ~IRiskRule() = default;
    virtual RiskVerdict validate(const OrderRequest& order, const MarketSnapshot& market) = 0;
};

}  // namespace hft
