#pragma once

#include "hft/itch_50.hpp"
#include "hft/protocol/itch_codec.hpp"
#include <string>
#include <array>
#include <netinet/in.h>
#include <sys/socket.h>
#include <atomic>
#include <cstddef>
#include <iostream>
#include <string>
#include <string_view>
#include <type_traits>

namespace exchange::publisher {

namespace itch50 = hft::protocol::itch50;   // local alias for the publish() overloads

class MarketDataPublisher {
private:
    int socket_fd_;
    sockaddr_in dest_addr_{};
    std::atomic<uint64_t> next_seq_{1};

    #include "MarketDataOrderPublisher.tpp"

public:
    MarketDataPublisher(const std::string& ip, int port);
    ~MarketDataPublisher();

    //overloads so that std::visit works appropriately
    void publish(const itch50::AddOrderMessage& m){ publish_add_order(m); }
    void publish(const itch50::OrderExecutedMessage& m){ publish_execution(m); }
    void publish(const itch50::OrderExecutedWithPriceMessage& m){ publish_execution_with_price(m); }
    void publish(const itch50::OrderCancelMessage& m){ publish_cancellation(m); }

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
};

}  // namespace exchange::publisher
