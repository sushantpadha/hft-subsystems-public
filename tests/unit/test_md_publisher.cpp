#include <gtest/gtest.h>
#include "../../exchange/publisher/MarketDataPublisher.hpp"
#include "hft/itch_50.hpp"
#include "hft/endian.hpp"
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>

using namespace exchange::publisher;
using namespace hft::protocol::itch50;
using hft::common::swap16;
using hft::common::swap32;
using hft::common::swap64;

// Binds a UDP socket on 127.0.0.1 at an ephemeral port and returns the fd and port.
static int bind_loopback_udp(int& out_port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = 0;  // let the OS pick
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        close(fd); return -1;
    }

    socklen_t len = sizeof(addr);
    getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
    out_port = ntohs(addr.sin_port);

    // 200 ms receive timeout so a missing send fails fast rather than hanging
    timeval tv{0, 200'000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return fd;
}

// publish_add_order must send a UDP packet whose first byte is 'A' (MessageHeader
// message_type) and whose body fields are big-endian encoded.
TEST(MarketDataPublisherTest, EmitsBigEndianAddOrder) {
    int port = 0;
    int recv_fd = bind_loopback_udp(port);
    ASSERT_GE(recv_fd, 0) << "failed to bind loopback UDP socket";

    MarketDataPublisher pub("127.0.0.1", port);

    AddOrderMessage msg{};
    msg.order_reference_number = swap64(42);
    msg.buy_sell_indicator = 'B';
    msg.shares = swap32(100);
    std::memcpy(msg.stock, "AAPL    ", 8);
    msg.price = swap32(15000);
    pub.publish_add_order(msg);

    char buf[256]{};
    ssize_t n = recv(recv_fd, buf, sizeof(buf), 0);
    close(recv_fd);

    ASSERT_GT(n, 0) << "no packet received — publish_add_order not implemented";

    // The packet is MoldUDP-lite framed: [MoldUdpLiteHeader][MessageHeader][body].
    // The MessageHeader (and its 'A' type byte) sits *after* the outer frame.
    ASSERT_GE(n, static_cast<ssize_t>(sizeof(MoldUdpLiteHeader) + sizeof(MessageHeader)));
    const auto* hdr = reinterpret_cast<const MessageHeader*>(buf + sizeof(MoldUdpLiteHeader));
    EXPECT_EQ(hdr->message_type, 'A');

    // Body must contain the big-endian encoded fields
    ASSERT_GE(n, static_cast<ssize_t>(sizeof(MoldUdpLiteHeader) + sizeof(MessageHeader) + sizeof(AddOrderMessage)));
    const auto* body = reinterpret_cast<const AddOrderMessage*>(
        buf + sizeof(MoldUdpLiteHeader) + sizeof(MessageHeader));
    EXPECT_EQ(swap32(body->shares), 100u);
    EXPECT_EQ(swap32(body->price),  15000u);
    EXPECT_EQ(swap64(body->order_reference_number), 42u);
}

// Two successive publishes must carry strictly increasing, contiguous sequence
// numbers in the MoldUdpLiteHeader outer frame.
TEST(MarketDataPublisherTest, StampsMonotonicSequenceNumber) {
    int port = 0;
    int recv_fd = bind_loopback_udp(port);
    ASSERT_GE(recv_fd, 0) << "failed to bind loopback UDP socket";

    MarketDataPublisher pub("127.0.0.1", port);

    AddOrderMessage msg{};
    msg.order_reference_number = swap64(1);
    msg.buy_sell_indicator = 'B';
    msg.shares = swap32(10);
    std::memcpy(msg.stock, "AAPL    ", 8);
    msg.price = swap32(10000);
    pub.publish_add_order(msg);
    pub.publish_add_order(msg);

    char buf1[256]{}, buf2[256]{};
    ssize_t n1 = recv(recv_fd, buf1, sizeof(buf1), 0);
    ssize_t n2 = recv(recv_fd, buf2, sizeof(buf2), 0);
    close(recv_fd);

    ASSERT_GT(n1, 0) << "first packet not received — publish_add_order not implemented";
    ASSERT_GT(n2, 0) << "second packet not received";

    using hft::protocol::itch50::MoldUdpLiteHeader;
    ASSERT_GE(n1, static_cast<ssize_t>(sizeof(MoldUdpLiteHeader)));
    ASSERT_GE(n2, static_cast<ssize_t>(sizeof(MoldUdpLiteHeader)));

    const auto* frame1 = reinterpret_cast<const MoldUdpLiteHeader*>(buf1);
    const auto* frame2 = reinterpret_cast<const MoldUdpLiteHeader*>(buf2);

    uint64_t seq1 = swap64(frame1->sequence_number);
    uint64_t seq2 = swap64(frame2->sequence_number);
    EXPECT_EQ(seq2, seq1 + 1) << "sequence numbers must be contiguous (seq[1] == seq[0] + 1)";
}
