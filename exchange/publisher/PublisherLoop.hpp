#pragma once

#include<atomic>
#include<array>
#include<variant>
#include "hft/exchange_queue.hpp"
#include "MarketDataPublisher.hpp"

namespace exchange::publisher{

// Single consumer of all K ITCH rings -> dispatch to the typed publish_*.
// One thread => monotonic, contiguous feed seqno (stamped in publish_order).
template<size_t N>
void publisher_loop(std::array<hft::ItchRing,N>& itch,
                    MarketDataPublisher& pub,
                    std::atomic<bool>& running){
    hft::ItchEvent e;
    while(running.load(std::memory_order_relaxed)){
        for(auto& ring : itch){
            if(!ring.try_pop(e)) continue;
            std::visit([&](const auto& m){ pub.publish(m); }, e.msg);
        }
    }
}

}
