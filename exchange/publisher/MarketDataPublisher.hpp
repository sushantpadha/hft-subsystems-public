#pragma once

#include "hft/itch_50.hpp"
#include "hft/protocol/itch_codec.hpp"
#include <string>
#include <array>
#include <netinet/in.h>
#include <sys/socket.h>
#include <atomic>
#include <cstddef>

namespace exchange::publisher {

class MarketDataPublisher {
private:
    int socket_fd_;
    sockaddr_in dest_addr_{};
    std::atomic<uint64_t> next_seq_{1};

    #include "MarketDataOrderPublisher.tpp"

public:
    MarketDataPublisher(const std::string& ip, int port);
    ~MarketDataPublisher();

    void publish_add_order(const hft::protocol::itch50::AddOrderMessage& msg) {
        publish_order('A', msg);
    }

    void publish_execution(const hft::protocol::itch50::OrderExecutedMessage& msg) {
        publish_order('E', msg);
    }

    void publish_cancellation(const hft::protocol::itch50::OrderCancelMessage& msg) {
        publish_order('D', msg);
    }

    void publish_execution_with_price(const hft::protocol::itch50::OrderExecutedWithPriceMessage& msg) {
        publish_order('C', msg);
    }

    void publish_replace(const hft::protocol::itch50::OrderReplaceMessage& msg) {
        publish_order('U', msg);
    }
    // void publish_add_order(const hft::protocol::itch50::AddOrderMessage& msg);
    // void publish_execution(const hft::protocol::itch50::OrderExecutedMessage& msg);
};

}  // namespace exchange::publisher
