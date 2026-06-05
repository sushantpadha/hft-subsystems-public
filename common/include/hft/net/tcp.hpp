#pragma once
// TCP helpers: reliable read/write and a simple listening socket.
//
// read_exact  — loop until exactly buf.size() bytes have been read.
//               Handles EINTR and short reads. Returns false on EOF or error.
// write_all   — loop until all bytes have been written.
//               Returns false on error.
// TcpListener — SO_REUSEADDR bind+listen; accept() returns a SocketHandle.

#include <span>
#include <cerrno>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include "hft/socket_handle.hpp"

namespace hft::net {

inline bool read_exact(int fd, std::span<std::byte> buf) {
    size_t total = 0;
    while (total < buf.size()) {
        ssize_t n = ::recv(fd,
                           buf.data() + total,
                           buf.size() - total,
                           MSG_WAITALL);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;  // EOF or error
        }
        total += static_cast<size_t>(n);
    }
    return true;
}

inline bool write_all(int fd, std::span<const std::byte> buf) {
    size_t total = 0;
    while (total < buf.size()) {
        ssize_t n = ::send(fd,
                           buf.data() + total,
                           buf.size() - total,
                           MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        total += static_cast<size_t>(n);
    }
    return true;
}

class TcpListener {
public:
    explicit TcpListener(uint16_t port, int backlog = 16) {
        fd_ = SocketHandle{::socket(AF_INET, SOCK_STREAM, 0)};
        if (!fd_) return;

        const int yes = 1;
        ::setsockopt(fd_.get(), SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

        sockaddr_in addr{};
        addr.sin_family      = AF_INET;
        addr.sin_port        = htons(port);
        addr.sin_addr.s_addr = INADDR_ANY;

        if (::bind(fd_.get(),
                   reinterpret_cast<const sockaddr*>(&addr),
                   sizeof(addr)) < 0 ||
            ::listen(fd_.get(), backlog) < 0) {
            fd_ = SocketHandle{};
        }
    }

    bool is_valid() const noexcept { return fd_.is_valid(); }

    // Blocks until a client connects. Returns an invalid handle on error.
    SocketHandle accept() {
        return SocketHandle{::accept(fd_.get(), nullptr, nullptr)};
    }

private:
    SocketHandle fd_;
};

}  // namespace hft::net
