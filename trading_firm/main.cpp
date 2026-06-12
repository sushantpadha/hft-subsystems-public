// trading_firm_node: boots the Trading Firm Cage as a single OS process.
//
// Wiring (top-down):
//   signal_generator / exchange ITCH feed (UDP)
//     → FeedHandler::handle_packet
//     → StrategyEngine::on_bbo_update
//     → SmartOrderRouter::route_order
//     → TcpVenueClient::send
//     → RiskGateway::validate_order
//     → OUCH TCP → exchange_node
//
// TcpVenueClient (defined below) is node-plumbing — not graded, AI-allowed.
// Assessed student work lives in:
//   trading_firm/feed_handler/FeedHandler.cpp     (Group 1)
//   trading_firm/strategy/StrategyEngine.cpp      (Group 5 harness; Groups 1 & 2 strategies)
//   trading_firm/sor/SmartOrderRouter.cpp         (Group 3)
//   trading_firm/risk_gateway/RiskGateway.cpp     (Group 4)
//
// Usage:
//   trading_firm_node [--signal-port 12345] [--exec-port 12346]
//                     [--exchange-ip 127.0.0.1] [--exchange-port 9001]
//                     [--max-shares 1000] [--collar-bps 500] [--max-msgs 100]
//                     [--firm-id 0]   per-firm token prefix (0..99), keeps
//                                     order tokens unique across firms

#include <arpa/inet.h>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <memory>
#include <vector>

#include "hft/endian.hpp"
#include "hft/interfaces/venue.hpp"
#include "hft/order_token.hpp"
#include "hft/net/tcp.hpp"
#include "hft/net/udp.hpp"
#include "hft/protocol/ouch_codec.hpp"

#include "execution_report_router/ExecutionReportRouter.hpp"
#include "feed_handler/FeedEventLoop.hpp"
#include "feed_handler/FeedHandler.hpp"
#include "risk_gateway/RiskFeedTap.hpp"
#include "risk_gateway/RiskGateway.hpp"
#include "sor/SmartOrderRouter.hpp"
#include "strategy/StrategyEngine.hpp"
#include "strategy/strategies/CrossVenue.hpp"
#include "strategy/strategies/MeanReversion.hpp"
#include "strategy/strategies/MomentumStrategy.hpp"
#include "strategy/strategies/OrderBookImbalance.hpp"

using namespace hft::common;
using namespace hft::protocol::ouch42;

static volatile std::sig_atomic_t g_stop = 0;
// Set when the FeedEventLoop is running so SIGINT/SIGTERM can break epoll_wait.
static trading::feed::FeedEventLoop* g_loop = nullptr;
static void on_signal(int) {
    g_stop = 1;
    if (g_loop) g_loop->stop();
}

// ---------------------------------------------------------------------------
// Node-plumbing only — not graded, AI-allowed.
//
// TcpVenueClient: implements IVenueClient by sending OUCH over TCP.
// Converts ChildOrder → EnterOrderMessage, validates through RiskGateway,
// then serialises and writes to the exchange socket.
//
// A background thread reads execution reports (A / E / C) back from the
// exchange and logs them; it does not yet feed them to StrategyEngine or SOR
// (that is the IExecutionListener plumbing owned by Group 5).
// ---------------------------------------------------------------------------
struct TcpVenueClient : public hft::IVenueClient {
    trading::risk::RiskGateway& risk_;
    trading::exec_listener::ExecutionReportRouter& exec_report_router_;
    int          fd_{-1};
    bool         connected_{false};
    uint8_t      firm_id_{0};  // per-firm token prefix, assigned at startup
    std::mutex   send_mu_;


    TcpVenueClient(trading::risk::RiskGateway& risk,
                   const std::string& ip, int port, trading::exec_listener::ExecutionReportRouter& exec_report_router,
                   uint8_t firm_id = 0)
        : risk_(risk), exec_report_router_(exec_report_router), firm_id_(firm_id)
    {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd_ < 0) { std::cerr << "[venue_client] socket() failed\n"; return; }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port   = htons(static_cast<uint16_t>(port));
        ::inet_pton(AF_INET, ip.c_str(), &addr.sin_addr);

        if (::connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
            std::cerr << "[venue_client] connect to " << ip << ":" << port
                      << " failed — will not send orders until exchange is up\n";
            ::close(fd_);
            fd_ = -1;
            return;
        }

        connected_ = true;
        std::cout << "[venue_client] Connected to exchange " << ip << ":" << port << "\n";
        // No recv thread: FeedEventLoop calls poll_once() when fd_ is readable.
    }

    ~TcpVenueClient() {
        if (fd_ >= 0) ::close(fd_);
    }

    int  fd()        const { return fd_; }
    bool connected() const { return connected_; }
    hft::SendResult send(const hft::CancelOrder& order) override{
          if (!connected_)
            return {hft::SendStatus::Disconnected};

        CancelOrderMessage msg{};

        // Firm-prefixed token from the order id; must match the token used when
        // the order was originally sent so the exchange can find the resting order.
        const hft::OrderToken token = hft::make_order_token(firm_id_, order.cancel_order);
        std::memcpy(msg.user_order_token, token.data(), token.size());
        msg.message_type ='X';
        msg.shares = swap32( order.shares);
        std::array<std::byte, sizeof(msg)> buf{};
        hft::protocol::ouch42::encode_cancel_order(msg, buf);

        std::lock_guard lock{send_mu_};
        if (!hft::net::write_all(fd_, buf)) {
            std::cerr << "[venue_client] write_all failed\n";
            return {hft::SendStatus::Disconnected};
        }
        std::cout << "[venue_client] Sent cancel: token="
                  << std::string_view(msg.user_order_token, 14)
                  << " shares=" << swap32(msg.shares) << "\n";
        return {hft::SendStatus::Sent};
    }

      hft::SendResult send(const hft::ChildOrder& order) override {
        if (!connected_)
            return {hft::SendStatus::Disconnected};

        EnterOrderMessage msg{};

        // Firm-prefixed token from child_id: the per-firm prefix keeps tokens
        // globally unique across firms sharing the exchange's order map.
        const hft::OrderToken token = hft::make_order_token(firm_id_, order.child_id);
        std::memcpy(msg.user_order_token, token.data(), token.size());
        msg.message_type='O';
        msg.buy_sell_indicator = (order.side == hft::Side::Buy) ? 'B' : 'S';
        msg.shares             = swap32(order.quantity); //! Quantity is now uint32_t directly
        std::memcpy(msg.stock, order.symbol.data(), 8); //! Symbol is now std::array<char,8> directly
        msg.price              = swap32(static_cast<uint32_t>(order.price)); //! Price is now int64_t directly
        msg.time_in_force      = swap32(99999u);  // GTC
        msg.display            = 'Y';
        msg.capacity           = 'O';
        msg.intermarket_sweep  = 'N';
        msg.minimum_quantity   = 0;
        msg.cross_type         = 'N';
        msg.customer_type      = 'N';

        char reject_reason{};
        if (!risk_.validate_order(msg, &reject_reason)) {
            std::cerr << "[venue_client] Risk REJECTED order (reason="
                      << reject_reason << ")\n";
            return {hft::SendStatus::QueueFull};
        }

        std::array<std::byte, sizeof(msg)> buf{};
        encode_enter_order(msg, buf);

        std::lock_guard lock{send_mu_};
        if (!hft::net::write_all(fd_, buf)) {
            std::cerr << "[venue_client] write_all failed\n";
            return {hft::SendStatus::Disconnected};
        }
        std::cout << "[venue_client] Sent order: token="
                  << std::string_view(msg.user_order_token, 14)
                  << " side=" << msg.buy_sell_indicator
                  << " qty=" << swap32(msg.shares)
                  << " price=" << swap32(msg.price) / 10000.0
                  << "\n";
        return {hft::SendStatus::Sent};
    }



    // Strip the firm prefix back to the original un-prefixed token in place, so
    // everything downstream (StrategyEngine, SOR) sees tokens in their original
    // form and never needs to know prefixes exist. The prefix lives only on the
    // wire — added in send(), removed here.
    static void strip_token(char* token14) {
        hft::OrderToken t{};
        std::memcpy(t.data(), token14, t.size());
        const hft::OrderToken s = hft::strip_firm_prefix(t);
        std::memcpy(token14, s.data(), s.size());
    }

    // Read and dispatch one OUCH exec report (epoll re-fires if more queued).
    void poll_once() {
        std::array<std::byte, 1> type_buf{};
        if (!hft::net::read_exact(fd_, type_buf)) return;
        const char type = static_cast<char>(type_buf[0]);

        if (type == 'A') {
            std::array<std::byte, sizeof(OrderAcceptedMessage)-1> body{};
            if (!hft::net::read_exact(fd_, body)) return;
            auto r = decode_accepted(body);
            if (r.ok()) {
                auto msg = r.value();
                strip_token(msg.user_order_token);
                exec_report_router_.on_order_accepted(msg);
            }

        } else if (type == 'E') {
            std::array<std::byte, sizeof(OrderExecutedMessage)-1> body{};
            if (!hft::net::read_exact(fd_, body)) return;
            auto r = hft::protocol::ouch42::decode_executed(body);
            if (r.ok()) {
                auto msg = r.value();
                strip_token(msg.user_order_token);
                std::cout << "[venue_client] Executed: token="
                          << std::string_view(msg.user_order_token, 14)
                          << "  shares=" << swap32(msg.executed_shares)
                          << "  price="  << swap32(msg.executed_price) / 10000.0
                          << "\n";
                exec_report_router_.on_order_executed(msg);
            }

        } else if (type == 'C') {
            std::array<std::byte, sizeof(OrderCancelledMessage)-1> body{};
            if (!hft::net::read_exact(fd_, body)) return;
            auto r = hft::protocol::ouch42::decode_cancelled(body);
            if (r.ok()) {
                auto msg = r.value();
                strip_token(msg.user_order_token);
                std::cout << "[venue_client] Cancelled: token="
                          << std::string_view(msg.user_order_token, 14) << "\n";
                exec_report_router_.on_order_cancelled(msg);
            }

        } else if (type == 'J') {
            std::array<std::byte, sizeof(OrderRejectedMessage)-1> body{};
            if (!hft::net::read_exact(fd_, body)) return;
            auto r = hft::protocol::ouch42::decode_rejected(body);
            if (r.ok()) {
                auto msg = r.value();
                strip_token(msg.user_order_token);
                std::cerr << "[venue_client] Rejected: reason="
                          << msg.reject_reason << "\n";
                exec_report_router_.on_order_rejected(msg);
            }
        }
    }
};

// A market-data venue: its ITCH feed port + OUCH exchange endpoint.
struct VenueCfg {
    uint16_t    feed_port{};
    std::string ex_ip{"127.0.0.1"};
    uint16_t    ex_port{};
};

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

int main(int argc, char** argv) {
    ::signal(SIGPIPE, SIG_IGN);  // don't crash on broken exchange TCP connection
    ::signal(SIGINT,  on_signal);
    ::signal(SIGTERM, on_signal);

    std::string exchange_ip    = "127.0.0.1";
    int         exchange_port  = 9001;
    int         signal_port    = 12345;
    uint32_t    max_shares     = 1000;
    int64_t     collar_bps     = 500;
    uint64_t    max_msgs       = 100;
    uint8_t     firm_id        = 0;     // per-firm token prefix (0..99)

    // Each --venue adds a venue (feed_port:ex_ip:ex_port); none => one default.
    std::vector<VenueCfg> venue_cfgs;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--exchange-ip"   && i+1 < argc) exchange_ip   = argv[++i];
        else if (a == "--exchange-port" && i+1 < argc) exchange_port = std::stoi(argv[++i]);
        else if (a == "--signal-port"   && i+1 < argc) signal_port   = std::stoi(argv[++i]);
        else if (a == "--max-shares"    && i+1 < argc) max_shares    = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (a == "--collar-bps"    && i+1 < argc) collar_bps    = std::stoll(argv[++i]);
        else if (a == "--max-msgs"      && i+1 < argc) max_msgs      = std::stoull(argv[++i]);
        else if (a == "--firm-id"       && i+1 < argc) firm_id       = static_cast<uint8_t>(std::stoul(argv[++i]) % 100);
        else if (a == "--venue"         && i+1 < argc) {
            // format: feed_port:ex_ip:ex_port  (e.g. 12345:127.0.0.1:9001)
            std::string s = argv[++i];
            const auto c1 = s.find(':');
            const auto c2 = s.rfind(':');
            if (c1 == std::string::npos || c2 == c1) {
                std::cerr << "[trading_firm_node] bad --venue (want feed_port:ex_ip:ex_port): "
                          << s << "\n";
                return 1;
            }
            venue_cfgs.push_back({static_cast<uint16_t>(std::stoul(s.substr(0, c1))),
                                  s.substr(c1 + 1, c2 - c1 - 1),
                                  static_cast<uint16_t>(std::stoul(s.substr(c2 + 1)))});
        }
    }

    if (venue_cfgs.empty())
        venue_cfgs.push_back({static_cast<uint16_t>(signal_port), exchange_ip,
                              static_cast<uint16_t>(exchange_port)});
    if (venue_cfgs.size() > 8) {  // FixedVector / MAX_VENUES capacity
        std::cerr << "[trading_firm_node] too many venues (max 8)\n";
        return 1;
    }

    std::cout << "[trading_firm_node] firm id : " << static_cast<int>(firm_id) << "\n";

    std::cout << "[trading_firm_node] " << venue_cfgs.size() << " venue(s):\n";
    for (std::size_t i = 0; i < venue_cfgs.size(); ++i)
        std::cout << "  venue " << i << ": ITCH UDP :" << venue_cfgs[i].feed_port
                  << "  ->  OUCH TCP " << venue_cfgs[i].ex_ip << ':'
                  << venue_cfgs[i].ex_port << "\n";

    // --- shared firm-side subsystems ---
    trading::exec_listener::ExecutionReportRouter exec_report_router;

    // --- per-venue order clients + risk gateways (own collar per venue) ---
    // Heap-allocate for stable addresses; VenueDetails.name/ip point into
    // venue_names / venue_cfgs.
    std::vector<std::unique_ptr<trading::risk::RiskGateway>> risks;
    std::vector<trading::risk::RiskGateway*>                 risk_ptrs;  // by VenueId, for the tap
    std::vector<std::unique_ptr<TcpVenueClient>>             clients;
    std::vector<std::string>                                 venue_names;  // keep .name alive
    hft::FixedVector<hft::VenueDetails, 8>                   venue_details;
    risks.reserve(venue_cfgs.size());
    risk_ptrs.reserve(venue_cfgs.size());
    clients.reserve(venue_cfgs.size());
    venue_names.reserve(venue_cfgs.size());
    for (std::size_t i = 0; i < venue_cfgs.size(); ++i) {
        const VenueCfg& vc = venue_cfgs[i];
        venue_names.push_back("V" + std::to_string(i));
        risks.push_back(std::make_unique<trading::risk::RiskGateway>(
            max_shares, collar_bps, max_msgs));
        risk_ptrs.push_back(risks[i].get());
        clients.push_back(std::make_unique<TcpVenueClient>(
            *risks[i], vc.ex_ip, vc.ex_port, exec_report_router, firm_id));
        venue_details.push_back({hft::VenueId{static_cast<uint8_t>(i)},
                                 venue_names[i].c_str(), vc.ex_ip.c_str(),
                                 vc.ex_port, clients[i].get()});
    }

    trading::sor::SmartOrderRouter           sor{venue_details};
    trading::strategy::StrategyEngine        strategy{sor};
    trading::strategy::MomentumStrategy      momentum{strategy.ctx()};
    trading::strategy::MeanReversionStrategy mean_rev{strategy.ctx()};
    trading::strategy::CrossVenueStrategy    cross_venue{strategy.ctx()};
    trading::strategy::OrderBookImbalance    obi{strategy.ctx()};
    strategy.add_strategy(&momentum);
    strategy.add_strategy(&mean_rev);
    strategy.add_strategy(&cross_venue);
    strategy.add_strategy(&obi);
    strategy.add_exec_listener(&momentum);
    strategy.add_exec_listener(&mean_rev);
    strategy.add_exec_listener(&cross_venue);
    strategy.add_exec_listener(&obi);
    exec_report_router.add_listener(strategy);

    trading::risk::RiskFeedTap tap{
        strategy, std::span<trading::risk::RiskGateway* const>{risk_ptrs}};
    auto feed = std::make_unique<trading::feed::FeedHandler>(tap);

    // --- per-venue feed receivers + SE registration ---
    std::vector<std::unique_ptr<hft::net::UdpReceiver>> receivers;
    std::vector<const hft::IVenueState*>                venue_states;
    std::vector<trading::feed::FeedEventLoop::Venue>    loop_venues;
    receivers.reserve(venue_cfgs.size());
    for (std::size_t i = 0; i < venue_cfgs.size(); ++i) {
        const hft::VenueId vid{static_cast<uint8_t>(i)};
        receivers.push_back(
            std::make_unique<hft::net::UdpReceiver>(venue_cfgs[i].feed_port));
        if (!receivers[i]->is_valid()) {
            std::cerr << "[trading_firm_node] Failed to bind UDP :"
                      << venue_cfgs[i].feed_port << "\n";
            return 1;
        }
        venue_states.push_back(feed->ensure_venue(vid));  // pre-create slot for SE
        loop_venues.push_back({receivers[i].get(), feed.get(), vid});
    }
    strategy.init_from(
        std::span<const hft::IVenueState*>{venue_states.data(), venue_states.size()});

    // --- epoll-driven receive loop over all venue sockets ---
    trading::feed::FeedEventLoop loop{
        std::span<trading::feed::FeedEventLoop::Venue>{loop_venues.data(),
                                                       loop_venues.size()}};

    // Fold each exec-report socket into the same epoll loop (no reader threads).
    for (auto& c : clients)
        if (c->connected())
            loop.add_source(c->fd(), [cp = c.get()] { cp->poll_once(); });

    g_loop = &loop;  // let the signal handler stop the loop

    std::cout << "[trading_firm_node] Running (Ctrl-C to stop)...\n";
    loop.run();  // blocks on epoll_wait until stop()
    g_loop = nullptr;

    std::cout << "[trading_firm_node] Stopped.\n";
    return 0;
}
