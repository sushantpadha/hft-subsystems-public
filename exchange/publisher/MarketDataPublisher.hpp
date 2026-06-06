#pragma once

#include "hft/itch_50.hpp"
#include <string>
#include <netinet/in.h>
#include <atomic>

namespace exchange::publisher {

class MarketDataPublisher {
private:
    int socket_fd_;
    sockaddr_in dest_addr_{};
    std::atomic<uint64_t> next_seq_{1};

public:
    MarketDataPublisher(const std::string& ip, int port);
    ~MarketDataPublisher();

    void publish_add_order(const hft::protocol::itch50::AddOrderMessage& msg);
    void publish_execution(const hft::protocol::itch50::OrderExecutedMessage& msg);
};

}  // namespace exchange::publisher
