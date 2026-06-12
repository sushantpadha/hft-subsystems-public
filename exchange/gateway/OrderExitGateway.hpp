#pragma once

#include "hft/exchange_queue.hpp"
#include "ConnRegistry.hpp"

#include <atomic>
#include <cstddef>

namespace exchange::gateway {
class OrderExitGateway {
private:
    hft::OuchRing* ouch_;
    std::size_t n_;
    ConnRegistry& reg_;
    std::atomic<bool>& running_;

public:
    OrderExitGateway(hft::OuchRing* ouch, std::size_t n, ConnRegistry& reg, std::atomic<bool>& running);

    void run();
};

}  // namespace exchange::gateway