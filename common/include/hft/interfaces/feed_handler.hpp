#pragma once

#include <cstddef>
#include "hft/event.hpp"

namespace hft {

class IFeedHandler {
public:
    virtual ~IFeedHandler() = default;
    
    virtual void handle_packet(const char* data, size_t len) = 0;
    virtual const BboUpdate& get_bbo(const Symbol& symbol) const = 0;
};

}  // namespace hft
