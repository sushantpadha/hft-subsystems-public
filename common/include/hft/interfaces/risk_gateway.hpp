#pragma once

#include "hft/ouch_42.hpp"

namespace hft {

class IRiskGateway {
public:
    virtual ~IRiskGateway() = default;
    
    virtual bool validate_order(
        const protocol::ouch42::EnterOrderMessage& order,
        char* out_reject_reason
    ) = 0;
};

}  // namespace hft
