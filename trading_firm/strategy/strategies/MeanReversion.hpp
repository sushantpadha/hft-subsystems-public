#pragma once

#include "hft/interfaces/market_data_sink.hpp"
#include "hft/interfaces/smart_order_router.hpp"
#include "hft/interfaces/strategy.hpp"
#include "../SEContext.hpp"

namespace trading::strategy {
class MeanReversionStrategy : public hft::IStrategy {
private:
    static constexpr int TICKS_THRESHOLD = 10; // mid deviation from rolling window mean
    
    const SEContext& ctx_;
    hft::ISmartOrderRouter* router_{nullptr};
public:
  MeanReversionStrategy(const SEContext &ctx) : ctx_(ctx) {}

  virtual ~MeanReversionStrategy() = default;
  void set_router(hft::ISmartOrderRouter *router) override { router_ = router; }
  void on_update(const hft::BookUpdate &update) override;
};
}  // namespace trading::strategy