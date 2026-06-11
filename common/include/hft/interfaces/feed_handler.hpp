#pragma once

#include <cstddef>
#include "hft/event.hpp"

namespace hft {

// ! added by grp1
// live view of one venue, owned by FeedHandler
// derived analytics (rolling windows, ...) are the SE's responsibility.
class IVenueState
{
public:
    virtual ~IVenueState() = default;

    virtual VenueId venue_id() const = 0;

    virtual bool is_stale() const = 0;

    virtual const BookUpdate &bbo(const Symbol &) const = 0;

    // general call; depth_qty and depth_price are just aliases
    virtual DepthEntry depth_at(const Symbol &, Side, int level) const = 0;
};

class IFeedHandler {
public:
    virtual ~IFeedHandler() = default;

    virtual void handle_packet(const char *data, size_t len, VenueId) = 0;
    virtual const IVenueState *get_venue_state(VenueId) const = 0;
};

}  // namespace hft
