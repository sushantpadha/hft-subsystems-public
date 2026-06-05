#pragma once

#include <cstdint>
#include "hft/event.hpp"

namespace hft {

enum class SendStatus : uint8_t {
    Sent,
    QueueFull,
    Disconnected,
};

struct SendResult {
    SendStatus status{};
};

class IOrderGateway {
public:
    virtual ~IOrderGateway() = default;
    virtual SendResult send(const OrderRequest& order) = 0;
};

}  // namespace hft
