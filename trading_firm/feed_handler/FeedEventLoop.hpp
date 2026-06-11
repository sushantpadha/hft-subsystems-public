#pragma once

#include <cstddef>
#include <span>

#include "hft/interfaces/feed_handler.hpp"
#include "hft/net/udp.hpp"
#include "hft/types.hpp"

namespace trading::feed {

class FeedEventLoop {
public:
    struct Venue {
        hft::net::UdpReceiver* rx{nullptr};
        hft::IFeedHandler*     fh{nullptr};
        hft::VenueId           id{0};
    };

    explicit FeedEventLoop(std::span<Venue> venues) : venues_(venues) {}

    std::size_t run(int max_wakes = 0);

    void stop() noexcept { running_ = false; }

private:
    std::span<Venue> venues_;
    volatile bool    running_{true};

    static constexpr std::size_t kBufCapacity = 2048;
    std::byte buf_[kBufCapacity];
};

}  // namespace trading::feed
