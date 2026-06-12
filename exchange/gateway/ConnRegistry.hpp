#pragma once

#include "hft/socket_handle.hpp"
#include "hft/types.hpp"

#include <mutex>
#include <unordered_map>

namespace exchange::gateway {

class ConnRegistry {
public:
    void add(hft::ConnId id, hft::SocketHandle sock) {
        std::lock_guard<std::mutex> l(m_);
        map_[id] = std::move(sock);
    }

    bool fd_for(hft::ConnId id, int& out_fd) {
        std::lock_guard<std::mutex> l(m_);
        auto it = map_.find(id);
        if (it == map_.end()) return false;
        out_fd = it->second.get();
        return true;
    }

    void remove(hft::ConnId id) {
        std::lock_guard<std::mutex> l(m_);
        map_.erase(id);
    }

private:
    std::mutex m_;
    std::unordered_map<hft::ConnId, hft::SocketHandle> map_;
};

} // namespace exchange::gateway