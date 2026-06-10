#pragma once

#include "hft/interfaces/feed_handler.hpp"
#include "hft/interfaces/market_data_sink.hpp"

#include <memory>

namespace trading::feed {

class FeedHandler final : public hft::IFeedHandler, public hft::IVenueState {
public:
  explicit FeedHandler(hft::IMarketDataSink &sink);
  ~FeedHandler() override;

  FeedHandler(const FeedHandler &) = delete;
  FeedHandler &operator=(const FeedHandler &) = delete;

  void handle_packet(const char *data, size_t len,
                     hft::VenueId venue_id = 0) override;
  const hft::IVenueState *get_venue_state(hft::VenueId venue_id) const override;

  hft::VenueId venue_id() const override;
  bool is_stale() const override;
  const hft::BookUpdate &bbo(const hft::Symbol &symbol) const override;
  hft::Quantity depth_qty(const hft::Symbol &symbol, hft::Side side,
                          int level) const override;
  hft::Price depth_price(const hft::Symbol &symbol, hft::Side side,
                         int level) const override;

private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace trading::feed
