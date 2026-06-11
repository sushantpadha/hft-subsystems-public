#pragma once

#include "hft/event.hpp"

namespace hft {

class IVenueClient {
public:
    virtual ~IVenueClient() = default;
    virtual SendResult send(const ChildOrder& order) = 0;
    virtual SendResult send(const CancelOrder& order)=0;
    virtual SendResult send(const ReplaceOrder& order)=0;
};

// Non-owning venue registry entry. Built once at startup in main(),
// passed as const ref to FH, SOR, etc. IVenueClient owned by caller.
struct VenueDetails {
    VenueId      id{};
    const char*  name{};      // string literal
    const char*  ip{};        // string literal
    uint16_t     port{};
    IVenueClient* client{};   // non-owning; caller owns the concrete object
};



}  // namespace hft
