// Minimal "trading firm" client for an end-to-end exchange test.
// - connects TCP to the OUCH port, sends EnterOrder messages on the wire,
// - reads OUCH responses (A/E/C/J) back and prints them,
// - listens on the ITCH UDP port and counts feed datagrams.
//
// Usage: firm_client <ouch_port> <md_port>
// Build:  g++ -std=c++23 -I common/include tests/integration/firm_client.cpp -o /tmp/firm

#include "hft/ouch_42.hpp"
#include "hft/itch_50.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/endian.hpp"
#include <span>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace ouch = hft::protocol::ouch42;
using hft::common::swap32;
using hft::common::swap64;

static int connect_tcp(int port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (::connect(fd, (sockaddr*)&a, sizeof(a)) < 0) { perror("connect"); return -1; }
    return fd;
}

static int bind_udp(int port) {
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    int yes = 1; setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(fd, (sockaddr*)&a, sizeof(a)) < 0) { perror("udp bind"); return -1; }
    timeval tv{0, 300000}; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return fd;
}

static ouch::EnterOrderMessage mk_enter(char side, uint32_t shares, uint32_t price,
                                        const char* sym8, const char* tok14) {
    ouch::EnterOrderMessage o{};
    o.message_type = 'O';
    o.buy_sell_indicator = side;
    o.shares = swap32(shares);
    std::memcpy(o.stock, sym8, 8);
    o.price = swap32(price);
    o.time_in_force = swap32(99999);
    o.display = 'Y';
    std::memcpy(o.user_order_token, tok14, 14);
    return o;
}

static bool read_n(int fd, void* buf, size_t n) {
    auto* p = static_cast<char*>(buf);
    while (n) { ssize_t k = ::recv(fd, p, n, 0); if (k <= 0) return false; p += k; n -= k; }
    return true;
}

int main(int argc, char** argv) {
    int ouch_port = (argc > 1) ? std::stoi(argv[1]) : 19001;
    int md_port   = (argc > 2) ? std::stoi(argv[2]) : 19002;

    int udp = bind_udp(md_port);                 // bind BEFORE sending so we catch the feed
    int fd  = connect_tcp(ouch_port);
    if (fd < 0) return 1;
    timeval tv{1, 0}; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    // 1) rest a sell, 2) cross it with a buy
    auto sell = mk_enter('S', 10, 10000, "AAPL    ", "FIRMSELL000001");
    auto buy  = mk_enter('B', 10, 10000, "AAPL    ", "FIRMBUY0000001");
    ::send(fd, &sell, sizeof(sell), 0);
    ::send(fd, &buy,  sizeof(buy),  0);
    std::printf("[firm] sent: SELL 10@10000 AAPL, BUY 10@10000 AAPL\n");

    // read OUCH responses until the socket times out
    std::printf("[firm] --- OUCH responses ---\n");
    int n_acc = 0, n_exec = 0, n_other = 0;
    for (;;) {
        char type;
        if (!read_n(fd, &type, 1)) break;        // timeout / closed
        if (type == 'A') {
            ouch::OrderAcceptedMessage m{}; m.message_type = 'A';
            if (!read_n(fd, reinterpret_cast<char*>(&m) + 1, sizeof(m) - 1)) break;
            std::printf("  ACCEPT  token=%.14s shares=%u ref=%llu\n",
                        m.user_order_token, swap32(m.shares),
                        (unsigned long long)swap64(m.order_reference_number));
            ++n_acc;
        } else if (type == 'E') {
            ouch::OrderExecutedMessage m{}; m.message_type = 'E';
            if (!read_n(fd, reinterpret_cast<char*>(&m) + 1, sizeof(m) - 1)) break;
            std::printf("  EXEC    token=%.14s shares=%u price=%u liq=%c match=%llu\n",
                        m.user_order_token, swap32(m.executed_shares),
                        swap32(m.executed_price), m.liquidity_flag,
                        (unsigned long long)swap64(m.match_number));
            ++n_exec;
        } else if (type == 'C') {
            ouch::OrderCancelledMessage m{}; m.message_type = 'C';
            if (!read_n(fd, reinterpret_cast<char*>(&m) + 1, sizeof(m) - 1)) break;
            std::printf("  CANCEL  token=%.14s\n", m.user_order_token); ++n_other;
        } else if (type == 'J') {
            ouch::OrderRejectedMessage m{}; m.message_type = 'J';
            if (!read_n(fd, reinterpret_cast<char*>(&m) + 1, sizeof(m) - 1)) break;
            std::printf("  REJECT  token=%.14s\n", m.user_order_token); ++n_other;
        } else { std::printf("  ?? type=0x%02x\n", (unsigned char)type); break; }
    }

    // drain + decode the ITCH feed
    namespace itch = hft::protocol::itch50;
    std::printf("[firm] --- ITCH feed (UDP) ---\n");
    int itch_dgrams = 0; size_t itch_bytes = 0;
    if (udp >= 0) {
        std::byte buf[2048];
        for (;;) {
            ssize_t k = ::recv(udp, buf, sizeof(buf), 0);
            if (k <= 0) break;
            ++itch_dgrams; itch_bytes += (size_t)k;
            auto fv = itch::unframe(std::span<const std::byte>(buf, (size_t)k));
            if (!fv.ok()) { std::printf("  [seq?] unframe failed\n"); continue; }
            const auto& f = fv.value();
            if (f.message_type == 'A') {
                const auto* m = reinterpret_cast<const itch::AddOrderMessage*>(f.body.data());
                std::printf("  seq=%llu  ADD_ORDER   ref=%llu %c %u @ %u  stock=%.8s\n",
                    (unsigned long long)f.sequence_number,
                    (unsigned long long)swap64(m->order_reference_number),
                    m->buy_sell_indicator, swap32(m->shares), swap32(m->price), m->stock);
            } else if (f.message_type == 'E') {
                const auto* m = reinterpret_cast<const itch::OrderExecutedMessage*>(f.body.data());
                std::printf("  seq=%llu  EXECUTED    ref=%llu shares=%u match=%llu\n",
                    (unsigned long long)f.sequence_number,
                    (unsigned long long)swap64(m->order_reference_number),
                    swap32(m->executed_shares),
                    (unsigned long long)swap64(m->match_number));
            } else {
                std::printf("  seq=%llu  type=%c\n",
                    (unsigned long long)f.sequence_number, f.message_type);
            }
        }
    }
    std::printf("[firm] --- summary ---\n");
    std::printf("  OUCH: %d accepts, %d executions, %d other\n", n_acc, n_exec, n_other);
    std::printf("  ITCH: %d datagrams, %zu bytes\n", itch_dgrams, itch_bytes);

    close(fd); if (udp >= 0) close(udp);
    return 0;
}
