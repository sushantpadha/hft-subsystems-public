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
#include "hft/net/tcp.hpp"
#include "hft/net/udp.hpp"
#include "hft/protocol/ouch_codec.hpp"

#include "feed_handler/FeedHandler.hpp"
#include "risk_gateway/RiskGateway.hpp"
#include "sor/SmartOrderRouter.hpp"
#include "strategy/StrategyEngine.hpp"
#include "execution_report_router/ExecutionReportRouter.hpp"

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
    uint64_t     next_token_{100000};
    std::mutex   send_mu_;
    std::thread  recv_thread_;


    TcpVenueClient(trading::risk::RiskGateway& risk,
                   const std::string& ip, int port, trading::exec_listener::ExecutionReportRouter& exec_report_router)
        : risk_(risk), exec_report_router_(exec_report_router)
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

        // Build 14-char token from child_id (format into a larger scratch buffer
        // then copy, because the %llu format can be wider than 14 chars).
        char token_buf[24];
        std::snprintf(token_buf, sizeof(token_buf), "%014llu",
                      static_cast<unsigned long long>(order.cancel_order));
        std::memcpy(msg.user_order_token, token_buf, 14);
        msg.message_type ='X';
        msg.shares = swap32( order.shares);
       
        char reject_reason{};
        // if (!risk_.validate_order(msg, &reject_reason)) {
        //     std::cerr << "[venue_client] Risk REJECTED order (reason="
        //               << reject_reason << ")\n";
        //     return {hft::SendStatus::QueueFull};
        // }

        std::array<std::byte, sizeof(msg)> buf{};
        hft::protocol::ouch42::encode_cancel_order(msg, buf);

        std::lock_guard lock{send_mu_};
        if (!hft::net::write_all(fd_, buf)) {
            std::cerr << "[venue_client] write_all failed\n";
            return {hft::SendStatus::Disconnected};
        }
        return {hft::SendStatus::Sent};
    }



    hft::SendResult send(const hft::ReplaceOrder& order) override {
        if (!connected_)
            return {hft::SendStatus::Disconnected};

        ReplaceOrderMessage msg{};
  

        // Build 14-char token from child_id (format into a larger scratch buffer
        // then copy, because the %llu format can be wider than 14 chars).
        char token_buf[24];
        std::snprintf(token_buf, sizeof(token_buf), "%014llu", static_cast<unsigned long long>(order.new_id));
        std::memcpy(msg.replacement_token, token_buf, 14);
        std::snprintf(token_buf, sizeof(token_buf), "%014llu", static_cast<unsigned long long>(order.original_id));
        std::memcpy(msg.existing_token, token_buf, 14);

        msg.shares = swap32(order.shares);
        msg.message_type = 'U';
        msg.time_in_force = swap32(order.time_in_force);
        msg.price = swap32(order.price);
        msg.display = 'Y';
        msg.minimum_quantity = swap32(order.minimum_quantity);
        

        // char reject_reason{};
        // if (!risk_.validate_order(msg, &reject_reason)) {
        //     std::cerr << "[venue_client] Risk REJECTED order (reason="
        //               << reject_reason << ")\n";
        //     return {hft::SendStatus::QueueFull};
        // }

        std::array<std::byte, sizeof(msg)> buf{};
        encode_replace_order(msg, buf);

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
       

        // Build 14-char token from child_id (format into a larger scratch buffer
        // then copy, because the %llu format can be wider than 14 chars).
        char token_buf[24];
        std::snprintf(token_buf, sizeof(token_buf), "%014llu",
                      static_cast<unsigned long long>(order.child_id));
        std::memcpy(msg.user_order_token, token_buf, 14);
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
    void recv_loop() {
        std::array<std::byte, 1> type_buf{};
        while (!g_stop) {
            if (!hft::net::read_exact(fd_, type_buf)) break;
            const char type = static_cast<char>(type_buf[0]);

            if (type == 'A') {
                std::array<std::byte, sizeof(OrderAcceptedMessage)-1> body{};
                if (!hft::net::read_exact(fd_, body)) break;
                auto r = decode_accepted(body);
                if (r.ok())
                    std::cout << "[venue_client] Accepted: token="
                              << std::string_view(r.value().user_order_token, 14) << "\n";

            } else if (type == 'E') {
                std::array<std::byte, sizeof(OrderExecutedMessage)-1> body{};
                if (!hft::net::read_exact(fd_, body)) break;
                auto r = hft::protocol::ouch42::decode_executed(body);
                if (r.ok())
                    std::cout << "[venue_client] Executed: token="
                              << std::string_view(r.value().user_order_token, 14)
                              << "  shares=" << swap32(r.value().executed_shares)
                              << "  price="  << swap32(r.value().executed_price) / 10000.0
                              << "\n";

            } else if (type == 'C') {
                std::array<std::byte, sizeof(OrderCancelledMessage)-1> body{};
                if (!hft::net::read_exact(fd_, body)) break;
                auto r = hft::protocol::ouch42::decode_cancelled(body);
                if (r.ok())
                    std::cout << "[venue_client] Cancelled: token="
                              << std::string_view(r.value().user_order_token, 14) << "\n";

            } else if (type == 'J') {
                std::array<std::byte, sizeof(OrderRejectedMessage)-1> body{};
                if (!hft::net::read_exact(fd_, body)) break;
                auto r = hft::protocol::ouch42::decode_rejected(body);
                if (r.ok())
                    std::cerr << "[venue_client] Rejected: reason="
                              << r.value().reject_reason << "\n";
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

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--exchange-ip"   && i+1 < argc) exchange_ip   = argv[++i];
        else if (a == "--exchange-port" && i+1 < argc) exchange_port = std::stoi(argv[++i]);
        else if (a == "--signal-port"   && i+1 < argc) signal_port   = std::stoi(argv[++i]);
        else if (a == "--max-shares"    && i+1 < argc) max_shares    = static_cast<uint32_t>(std::stoul(argv[++i]));
        else if (a == "--collar-bps"    && i+1 < argc) collar_bps    = std::stoll(argv[++i]);
        else if (a == "--max-msgs"      && i+1 < argc) max_msgs      = std::stoull(argv[++i]);
    }

    std::cout << "[trading_firm_node] ITCH UDP listen :" << signal_port << "\n"
              << "[trading_firm_node] OUCH TCP -> "
              << exchange_ip << ":" << exchange_port << "\n";
    hft::FixedVector<hft::VenueDetails, 8> venue_clients;
   
    // --- wire subsystems ---
    trading::risk::RiskGateway risk{max_shares, collar_bps, max_msgs};
    trading::exec_listener::ExecutionReportRouter exec_report_router;
    TcpVenueClient             venue{risk, exchange_ip, exchange_port, exec_report_router};
    std::string venue_name{"TCP"};
    hft::FixedVector<hft::VenueDetails, 8> venue_details;
    venue_details[0].client = &venue;
    venue_details[0].id = 0;
    venue_details[0].ip = exchange_ip.c_str();
    venue_details[0].name =  venue_name.c_str();
    venue_details[0].port = exchange_port;
    
    trading::sor::SmartOrderRouter sor{venue_details};
    trading::strategy::StrategyEngine strategy{sor};
    trading::feed::FeedHandler        feed{strategy};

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
        feed.handle_packet(reinterpret_cast<const char*>(buf.data()), result.value(), hft::VenueId{1}); //! VenueId required by IFeedHandler signature
    }

    std::cout << "[trading_firm_node] Stopped.\n";
    return 0;
}
