#pragma once
// UDP send/receive wrappers.
//
// UdpSender  — open a UDP socket and send datagrams to a fixed destination.
// UdpReceiver — bind to a port and receive datagrams with an optional timeout.
//
// Both wrap hft::SocketHandle so they are move-only and close-on-destroy.

#include <span>
#include <string_view>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "hft/socket_handle.hpp"
#include "hft/result.hpp"

namespace hft::net {

class UdpSender {
public:
    UdpSender(std::string_view ip, uint16_t port) {
        fd_ = SocketHandle{::socket(AF_INET, SOCK_DGRAM, 0)};
        dest_.sin_family = AF_INET;
        dest_.sin_port   = htons(port);
        ::inet_pton(AF_INET, ip.data(), &dest_.sin_addr);
    }

    bool is_valid() const noexcept { return fd_.is_valid(); }

    bool send(std::span<const std::byte> data) {
        return ::sendto(fd_.get(),
                        data.data(), data.size(), 0,
                        reinterpret_cast<const sockaddr*>(&dest_),
                        sizeof(dest_)) == static_cast<ssize_t>(data.size());
    }

private:
    SocketHandle fd_;
    sockaddr_in  dest_{};
};

class UdpReceiver {
public:
    explicit UdpReceiver(uint16_t port) {
        fd_ = SocketHandle{::socket(AF_INET, SOCK_DGRAM, 0)};
        if (!fd_) return;
        sockaddr_in addr{};
        addr.sin_family      = AF_INET;
        addr.sin_port        = htons(port);
        addr.sin_addr.s_addr = INADDR_ANY;
        if (::bind(fd_.get(),
                   reinterpret_cast<const sockaddr*>(&addr),
                   sizeof(addr)) < 0) {
            fd_ = SocketHandle{};
        }
    }

    bool is_valid() const noexcept { return fd_.is_valid(); }

    // Raw file descriptor — needed to register this socket with an event loop
    // (epoll_ctl / poll). Returns -1 if the socket failed to open/bind.
    int fd() const noexcept { return fd_.get(); }

    // Make recv() non-blocking (for epoll/poll-driven sockets).
    bool set_nonblocking() {
        int flags = ::fcntl(fd_.get(), F_GETFL, 0);
        if (flags < 0) return false;
        return ::fcntl(fd_.get(), F_SETFL, flags | O_NONBLOCK) == 0;
    }

    // Set a receive timeout in milliseconds (0 = block indefinitely).
    void set_timeout_ms(int ms) {
        timeval tv{ms / 1000, (ms % 1000) * 1000};
        ::setsockopt(fd_.get(), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    }

    // Returns bytes received, or Error on timeout or socket error.
    Result<size_t> recv(std::span<std::byte> buf) {
        ssize_t n = ::recv(fd_.get(), buf.data(), buf.size(), 0);
        if (n < 0) return Error{"recv failed or timed out"};
        return static_cast<size_t>(n);
    }

private:
    SocketHandle fd_;
};

}  // namespace hft::net
