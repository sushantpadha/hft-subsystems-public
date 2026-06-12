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
        std::cerr << "[md_publisher] failed to create UDP socket\n";
        return;
    }

    dest_addr_.sin_family = AF_INET;
    dest_addr_.sin_port = htons(port);
    inet_pton(AF_INET, ip.c_str(), &dest_addr_.sin_addr);

    std::cout << "[md_publisher] publishing ITCH UDP -> " << ip << ":" << port << "\n";
}

MarketDataPublisher::~MarketDataPublisher() {
    if (socket_fd_ >= 0) {
        close(socket_fd_);
    }
}




}  // namespace exchange::publisher
