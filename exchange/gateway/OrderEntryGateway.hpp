#pragma once

#include "hft/interfaces/matching_engine.hpp"
#include "hft/socket_handle.hpp"
#include <string>

namespace exchange::gateway {

class OrderEntryGateway {
private:
    std::string name_;
    int port_;
    hft::IMatchingEngine& engine_;

    void handle(hft::SocketHandle&& conn);
    bool send_result(hft::SocketHandle& conn, const MatchResult& result);

public:
    OrderEntryGateway(std::string name, int port, hft::IMatchingEngine& engine);
    
    // Binds TCP server socket and handles client OUCH connections
    void run();
};

}  // namespace exchange::gateway
