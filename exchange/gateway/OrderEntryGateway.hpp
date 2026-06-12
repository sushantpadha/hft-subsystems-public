#pragma once

#include "hft/exchange_queue.hpp"
#include "hft/socket_handle.hpp"
#include "hft/types.hpp"
#include "ConnRegistry.hpp"

#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

namespace exchange::gateway {
class OrderEntryGateway {
private:
    std::string name_;
    int port_;
    hft::IngressRing* ingress_;
    std::size_t max_conns_;
    ConnRegistry& reg_;

    std::mutex slot_mu_;
    std::vector<hft::ConnId> free_slots_;

    bool acquire_slot(hft::ConnId& out);
    void release_slot(hft::ConnId id);

    void connection_loop(hft::ConnId id, int fd);

public:
    OrderEntryGateway(std::string name, int port, hft::IngressRing* ingress, std::size_t max_conns, ConnRegistry& reg);

    void run();
};

}  // namespace exchange::gateway
