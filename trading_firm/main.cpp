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
#include <thread>
#include <unistd.h>

#include "hft/endian.hpp"
#include "hft/interfaces/venue.hpp"
#include "hft/order_token.hpp"
#include "hft/net/tcp.hpp"
#include "hft/net/udp.hpp"
#include "hft/protocol/ouch_codec.hpp"

#include "execution_report_router/ExecutionReportRouter.hpp"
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
static void on_signal(int) { g_stop = 1; }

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
    std::thread  recv_thread_;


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

        recv_thread_ = std::thread([this] { recv_loop(); });
    }

    ~TcpVenueClient() {
        if (fd_ >= 0) ::close(fd_);
        if (recv_thread_.joinable()) recv_thread_.join();
    }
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
        return {hft::SendStatus::Sent};
    }



private:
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

    void recv_loop() {
        std::array<std::byte, 1> type_buf{};
        while (!g_stop) {
            if (!hft::net::read_exact(fd_, type_buf)) break;
            const char type = static_cast<char>(type_buf[0]);

            if (type == 'A') {
                std::array<std::byte, sizeof(OrderAcceptedMessage)-1> body{};
                if (!hft::net::read_exact(fd_, body)) break;
                auto r = decode_accepted(body);
                if (r.ok()) {
                    auto msg = r.value();
                    strip_token(msg.user_order_token);
                    exec_report_router_.on_order_accepted(msg);
                }

            } else if (type == 'E') {
                std::array<std::byte, sizeof(OrderExecutedMessage)-1> body{};
                if (!hft::net::read_exact(fd_, body)) break;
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
                if (!hft::net::read_exact(fd_, body)) break;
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
                if (!hft::net::read_exact(fd_, body)) break;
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
    }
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

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--exchange-ip"   && i+1 < argc) exchange_ip   = argv[++i];
        else if (a == "--exchange-port" && i+1 < argc) exchange_port = std::stoi(argv[++i]);
        else if (a == "--signal-port"   && i+1 < argc) signal_port   = std::stoi(argv[++i]);
        else if (a == "--max-shares"    && i+1 < argc) max_shares    = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (a == "--collar-bps"    && i+1 < argc) collar_bps    = std::stoll(argv[++i]);
        else if (a == "--max-msgs"      && i+1 < argc) max_msgs      = std::stoull(argv[++i]);
        else if (a == "--firm-id"       && i+1 < argc) firm_id       = static_cast<uint8_t>(std::stoul(argv[++i]) % 100);
    }

    std::cout << "[trading_firm_node] ITCH UDP listen :" << signal_port << "\n"
              << "[trading_firm_node] OUCH TCP -> "
              << exchange_ip << ":" << exchange_port << "\n"
              << "[trading_firm_node] firm id        : " << static_cast<int>(firm_id) << "\n";
    hft::FixedVector<hft::VenueDetails, 8> venue_clients;

    // --- wire subsystems ---
    trading::risk::RiskGateway risk{max_shares, collar_bps, max_msgs};
    trading::exec_listener::ExecutionReportRouter exec_report_router;
    TcpVenueClient             venue{risk, exchange_ip, exchange_port, exec_report_router, firm_id};
    std::string venue_name{"TCP"};
    hft::FixedVector<hft::VenueDetails, 8> venue_details;
    venue_details.push_back({hft::VenueId{0}, venue_name.c_str(), exchange_ip.c_str(), static_cast<uint16_t>(exchange_port), &venue});

    trading::sor::SmartOrderRouter sor{venue_details};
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
    exec_report_router.add_listener(strategy);

    trading::risk::RiskFeedTap tap{strategy, risk};
    auto feed = std::make_unique<trading::feed::FeedHandler>(tap);

    // pre-create venue slot so SE can look up symbols before first packet
    const hft::IVenueState* vs = feed->ensure_venue(hft::VenueId{0});
    const hft::IVenueState* venue_arr[] = {vs};
    strategy.init_from(std::span<const hft::IVenueState*>{venue_arr, 1});

    // --- UDP receive loop ---
    hft::net::UdpReceiver receiver{static_cast<uint16_t>(signal_port)};
    if (!receiver.is_valid()) {
        std::cerr << "[trading_firm_node] Failed to bind UDP :" << signal_port << "\n";
        return 1;
    }
    receiver.set_timeout_ms(100);  // check g_stop every 100 ms

    std::cout << "[trading_firm_node] Running (Ctrl-C to stop)...\n";

    std::array<std::byte, 1500> buf{};
    while (!g_stop) {
        auto result = receiver.recv(buf);
        if (!result.ok()) continue;  // timeout or transient error — loop again
        feed->handle_packet(reinterpret_cast<const char*>(buf.data()), result.value(), hft::VenueId{1}); //! VenueId required by IFeedHandler signature
    }

    std::cout << "[trading_firm_node] Stopped.\n";
    return 0;
}
