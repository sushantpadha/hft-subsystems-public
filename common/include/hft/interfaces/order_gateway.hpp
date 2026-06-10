#pragma once

#include "hft/event.hpp"

namespace hft {

class IOrderGateway {
public:
    virtual ~IOrderGateway() = default;
    virtual SendResult send(const OrderRequest& order) = 0;
};

}  // namespace hft
