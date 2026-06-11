#include "FeedEventLoop.hpp"

#include <array>
#include <sys/epoll.h>
#include <unistd.h>

namespace trading::feed {

std::size_t FeedEventLoop::run(int max_wakes) {
    int ep = ::epoll_create1(0);
    if (ep < 0) return 0;

    for (Venue& v : venues_) {
        if (!v.rx || !v.fh || !v.rx->set_nonblocking()) continue;

        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.ptr = &v;
        ::epoll_ctl(ep, EPOLL_CTL_ADD, v.rx->fd(), &ev);
    }

    std::size_t dispatched = 0;
    int wakes = 0;
    std::array<epoll_event, 32> events{};

    while (running_ && (max_wakes == 0 || wakes < max_wakes)) {
        int n = ::epoll_wait(ep, events.data(), static_cast<int>(events.size()), 10);
        ++wakes;
        if (n <= 0) continue;

        for (int i = 0; i < n; ++i) {
            auto* v = static_cast<Venue*>(events[static_cast<std::size_t>(i)].data.ptr);
            while (true) {
                auto r = v->rx->recv({buf_, kBufCapacity});
                if (!r.ok()) break;
                v->fh->handle_packet(reinterpret_cast<const char*>(buf_), r.value(), v->id);
                ++dispatched;
            }
        }
    }

    ::close(ep);
    return dispatched;
}

}  // namespace trading::feed
