#include "FeedEventLoop.hpp"

#include <array>
#include <sys/epoll.h>
#include <unistd.h>

namespace trading::feed {

std::size_t FeedEventLoop::run(int max_wakes) {
    int ep = ::epoll_create1(0);
    if (ep < 0) return 0;

    // One tagged registration per watched fd (exactly one of v/s set).
    // Built once and never resized so the &r handed to epoll stays stable.
    struct Reg { Venue* v; FdSource* s; };
    std::vector<Reg> regs;
    regs.reserve(venues_.size() + sources_.size());
    for (Venue& v : venues_) {
        if (!v.rx || !v.fh || !v.rx->set_nonblocking()) continue;
        regs.push_back({&v, nullptr});
    }
    for (FdSource& s : sources_) {
        if (s.fd < 0 || !s.on_readable) continue;
        regs.push_back({nullptr, &s});
    }
    for (Reg& r : regs) {
        epoll_event ev{};
        ev.events   = EPOLLIN;
        ev.data.ptr = &r;
        ::epoll_ctl(ep, EPOLL_CTL_ADD, r.v ? r.v->rx->fd() : r.s->fd, &ev);
    }

    std::size_t dispatched = 0;
    int wakes = 0;
    std::array<epoll_event, 32> events{};

    while (running_ && (max_wakes == 0 || wakes < max_wakes)) {
        int n = ::epoll_wait(ep, events.data(), static_cast<int>(events.size()), 10);
        ++wakes;
        if (n <= 0) continue;

        for (int i = 0; i < n; ++i) {
            auto* r = static_cast<Reg*>(events[static_cast<std::size_t>(i)].data.ptr);
            if (r->v) {
                Venue* v = r->v;
                while (true) {
                    auto res = v->rx->recv({buf_, kBufCapacity});
                    if (!res.ok()) break;
                    v->fh->handle_packet(reinterpret_cast<const char*>(buf_), res.value(), v->id);
                    ++dispatched;
                }
            } else {
                r->s->on_readable();  // read one OUCH exec report
            }
        }
    }

    ::close(ep);
    return dispatched;
}

}  // namespace trading::feed
