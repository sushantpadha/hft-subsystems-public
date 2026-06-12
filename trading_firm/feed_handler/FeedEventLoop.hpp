#pragma once

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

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

    // single epoll loop - called whenever readable
    using ReadHandler = std::function<void()>;
    struct FdSource {
        int         fd{-1};
        ReadHandler on_readable;
    };

    explicit FeedEventLoop(std::span<Venue> venues) : venues_(venues) {}

    // Register an extra readable fd. Call before run().
    void add_source(int fd, ReadHandler on_readable) {
        sources_.push_back({fd, std::move(on_readable)});
    }

    std::size_t run(int max_wakes = 0);

    void stop() noexcept { running_ = false; }

private:
    std::span<Venue>      venues_;
    std::vector<FdSource> sources_;
    volatile bool         running_{true};

    static constexpr std::size_t kBufCapacity = 2048;
    std::byte buf_[kBufCapacity];
};

}  // namespace trading::feed
