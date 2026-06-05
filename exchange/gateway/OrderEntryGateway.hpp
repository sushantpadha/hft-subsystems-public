#pragma once

#include "hft/interfaces/matching_engine.hpp"
#include <string>

namespace exchange::gateway {

class OrderEntryGateway {
private:
    std::string name_;
    int port_;
    hft::IMatchingEngine& engine_;

public:
    OrderEntryGateway(std::string name, int port, hft::IMatchingEngine& engine);
    
    // Binds TCP server socket and handles client OUCH connections
    void run();
};

}  // namespace exchange::gateway
