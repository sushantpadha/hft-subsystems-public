#include "MarketDataPublisher.hpp"
#include "hft/protocol/itch_codec.hpp"
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <iostream>

namespace exchange::publisher {

// Socket setup is provided scaffolding — the marketable work is in the two
// publish_* methods below.
MarketDataPublisher::MarketDataPublisher(const std::string& ip, int port) {
    socket_fd_ = socket(AF_INET, SOCK_DGRAM, 0);
    if (socket_fd_ < 0) {
        std::cerr << "Failed to create publisher UDP socket" << std::endl;
        return;
    }

    dest_addr_.sin_family = AF_INET;
    dest_addr_.sin_port = htons(port);
    inet_pton(AF_INET, ip.c_str(), &dest_addr_.sin_addr);
}

MarketDataPublisher::~MarketDataPublisher() {
    if (socket_fd_ >= 0) {
        close(socket_fd_);
    }
}

void MarketDataPublisher::publish_add_order(const hft::protocol::itch50::AddOrderMessage& msg) {
    // TODO(group4): Serialize `msg` into a framed ITCH 5.0 datagram and send it
    // over UDP (see README §1, subsystem 7).
    //
    // Provided helpers to use (all in common/ — no need to implement these):
    //
    //   #include "hft/protocol/itch_codec.hpp"
    //
    std::array<std::byte, sizeof(msg)> body{};
    hft::protocol::itch50::encode_add_order(msg, body);   // struct → bytes
    
    std::array<std::byte, 512> datagram{};
    size_t n = hft::protocol::itch50::frame('A', body, 
        next_seq_.fetch_add(1UL), datagram);
    //   // datagram[0..n] is: [MoldUdpLiteHeader][MessageHeader][AddOrderMessage]
    
    // sendto is atomic!
    sendto(socket_fd_, datagram.data(), n, 0,
        reinterpret_cast<sockaddr*>(&dest_addr_), sizeof(dest_addr_));
    
    // Your job: keep next_seq_ incrementing across both publish_add_order and
    // publish_execution so the feed handler sees one contiguous sequence.
    // Add "uint64_t next_seq_{1};" to MarketDataPublisher.hpp's private section.
}

void MarketDataPublisher::publish_execution(const hft::protocol::itch50::OrderExecutedMessage& msg) {
    // TODO(group4): Same pattern as publish_add_order, but for OrderExecuted 'E'.
    //
    //   std::array<std::byte, sizeof(msg)> body{};
    //   hft::protocol::itch50::encode_executed(msg, body);
    //   size_t n = hft::protocol::itch50::frame('E', body, next_seq_++, datagram);
    //   sendto(...);
    std::array<std::byte, sizeof(msg)> body{};
    hft::protocol::itch50::encode_executed(msg, body);   // struct → bytes
    
    std::array<std::byte, 512> datagram{};
    size_t n = hft::protocol::itch50::frame('E', body, 
        next_seq_.fetch_add(1UL), datagram);
    //   // datagram[0..n] is: [MoldUdpLiteHeader][MessageHeader][AddOrderMessage]
    
    sendto(socket_fd_, datagram.data(), n, 0,
        reinterpret_cast<sockaddr*>(&dest_addr_), sizeof(dest_addr_));
}

}  // namespace exchange::publisher
