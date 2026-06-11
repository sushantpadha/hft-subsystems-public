#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <vector>

#include "hft/net/udp.hpp"
#include "../../trading_firm/feed_handler/FeedEventLoop.hpp"

using trading::feed::FeedEventLoop;

namespace {

struct MockFeedHandler : hft::IFeedHandler {
    int          calls{0};
    std::size_t  last_len{0};
    hft::VenueId last_venue{0};

    void handle_packet(const char*, std::size_t len, hft::VenueId v) override {
        ++calls;
        last_len = len;
        last_venue = v;
    }
    const hft::IVenueState* get_venue_state(hft::VenueId) const override {
        return nullptr;
    }
};

constexpr uint16_t kBasePort = 54100;

bool send_to(uint16_t port) {
    hft::net::UdpSender tx("127.0.0.1", port);
    std::array<std::byte, 16> payload{};
    return tx.send(std::span<const std::byte>(payload.data(), payload.size()));
}

}  // namespace

TEST(FeedEventLoop, DispatchesEachReadyVenueOnce) {
    hft::net::UdpReceiver v0(kBasePort + 0);
    hft::net::UdpReceiver v1(kBasePort + 1);
    hft::net::UdpReceiver v2(kBasePort + 2);
    ASSERT_TRUE(v0.is_valid() && v1.is_valid() && v2.is_valid());
    ASSERT_TRUE(v0.set_nonblocking() && v1.set_nonblocking() && v2.set_nonblocking());

    MockFeedHandler h0, h1, h2;
    std::array<FeedEventLoop::Venue, 3> venues{{
        {&v0, &h0, 0},
        {&v1, &h1, 1},
        {&v2, &h2, 2},
    }};

    ASSERT_TRUE(send_to(kBasePort + 0));
    ASSERT_TRUE(send_to(kBasePort + 2));

    FeedEventLoop loop(venues);
    const std::size_t dispatched = loop.run(/*max_wakes=*/4);

    EXPECT_EQ(dispatched, 2u);
    EXPECT_EQ(h0.calls, 1);
    EXPECT_EQ(h1.calls, 0);
    EXPECT_EQ(h2.calls, 1);
    EXPECT_EQ(h0.last_venue, 0);
    EXPECT_EQ(h2.last_venue, 2);
}
