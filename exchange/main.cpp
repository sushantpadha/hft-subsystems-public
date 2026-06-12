// exchange_node: boots the Exchange Cage as a single OS process.
//
// Wires MatchingEngine, MarketDataPublisher, and OrderEntryGateway together.
// The OEG is the blocking entry point (TCP accept loop). The thin
// PublishingEngine adapter below is node plumbing — it is not graded.
//
// Usage:
//   exchange_node [--ouch-port 9001] [--md-ip 127.0.0.1] [--md-port 12346]
//
// Assessed student work lives in:
//   exchange/matching/MatchingEngine.cpp      (Group 2)
//   exchange/gateway/OrderEntryGateway.cpp    (Group 3)
//   exchange/publisher/MarketDataPublisher.cpp (Group 4)

#include <iostream>
#include <string>
#include <fstream>
#include <algorithm>
#include <array>

#include "matching/MatchingEngine.hpp"
#include "gateway/OrderEntryGateway.hpp"
#include "publisher/MarketDataPublisher.hpp"
#include "sequencer/Sequencer.hpp"   // node-side sequencer/worker scaffolding (not wired yet)
#include "hft/endian.hpp"

namespace ouch42 = hft::protocol::ouch42;
namespace itch50 = hft::protocol::itch50;

// After every process_order call, forwards the execution result to the
// MarketDataPublisher so the ITCH feed reflects the match.

struct PublishingEngine : public hft::IMatchingEngine {
    exchange::matching::MatchingEngine real;
    exchange::publisher::MarketDataPublisher& pub;

    explicit PublishingEngine(exchange::publisher::MarketDataPublisher& p, const std::vector<std::string>& symbols) : real(symbols), pub(p) {}

    void process_order(
        const ouch42::EnterOrderMessage& order,
        hft::ConnId conn_id,
        hft::SeqNo seq,
        MatchResult& out_result
    ) override {
        real.process_order(order, conn_id, seq, out_result);

        if (out_result.accepted) {
            const Accept& acc = *out_result.accepted;
            itch50::AddOrderMessage itch_add{};

            itch_add.stock_locate = hft::common::swap16(acc.stock_locate);
            itch_add.tracking_number = hft::common::swap16(0);
            hft::common::store_48_bit_ts(itch_add.timestamp, hft::ns_since_midnight(acc.timestamp));
            itch_add.order_reference_number = hft::common::swap64(acc.order_reference_number);
            itch_add.buy_sell_indicator = hft::protocol::itch50::to_char(acc.buy_sell_indicator);
            itch_add.shares = hft::common::swap32(acc.order_quantity);
            std::copy(acc.symbol.begin(), acc.symbol.end(), itch_add.stock);
            itch_add.price = hft::common::swap32(static_cast<uint32_t>(acc.price));
            
            pub.publish_add_order(itch_add);

            for (const auto& fill : out_result.executions) {
                if (fill.at_display_price) {
                    hft::protocol::itch50::OrderExecutedMessage itch_exec{};
                    itch_exec.stock_locate = hft::common::swap16(fill.stock_locate);
                    itch_exec.tracking_number = hft::common::swap16(0);
                    hft::common::store_48_bit_ts(itch_exec.timestamp, hft::ns_since_midnight(fill.timestamp));
                    itch_exec.order_reference_number = hft::common::swap64(fill.order_reference_number);
                    itch_exec.executed_shares = hft::common::swap32(fill.shares);
                    itch_exec.match_number = hft::common::swap64(fill.match_id);

                    pub.publish_execution(itch_exec);
                } else {
                    hft::protocol::itch50::OrderExecutedWithPriceMessage itch_exec{};
                    itch_exec.stock_locate = hft::common::swap16(fill.stock_locate);
                    itch_exec.tracking_number = hft::common::swap16(0);
                    hft::common::store_48_bit_ts(itch_exec.timestamp, hft::ns_since_midnight(fill.timestamp));
                    itch_exec.order_reference_number = hft::common::swap64(fill.order_reference_number);
                    itch_exec.executed_shares = hft::common::swap32(fill.shares);
                    itch_exec.match_number = hft::common::swap64(fill.match_id);
                    itch_exec.printable = 'Y';
                    itch_exec.execution_price = hft::common::swap32(static_cast<uint32_t>(fill.price));

                    pub.publish_execution_with_price(itch_exec);
                }
            }
        }
    }

    void process_cancel_order(
        const ouch42::CancelOrderMessage& order,
        hft::ConnId conn_id,
        hft::SeqNo seq,
        MatchResult& out_result
    ) override {
        real.process_cancel_order(order, conn_id, seq, out_result);

        if (out_result.cancelled) {
            const Cancel& can = *out_result.cancelled;
            hft::protocol::itch50::OrderCancelMessage itch_can{};
            
            itch_can.stock_locate           = hft::common::swap16(can.stock_locate);
            itch_can.tracking_number        = hft::common::swap16(0);
            hft::common::store_48_bit_ts(itch_can.timestamp, hft::ns_since_midnight(can.timestamp));
            itch_can.order_reference_number = hft::common::swap64(can.order_reference_number);
            itch_can.canceled_shares        = hft::common::swap32(can.canceled_shares);
            
            pub.publish_cancellation(itch_can);
        }
    }
};

int main(int argc, char** argv) {
    std::string md_ip    = "127.0.0.1";
    int md_port  = 12346;
    int ouch_port = 9001;

    std::string file;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--ouch-port" && i+1 < argc) ouch_port = std::stoi(argv[++i]);
        else if (a == "--md-ip"     && i+1 < argc) md_ip     = argv[++i];
        else if (a == "--md-port"   && i+1 < argc) md_port   = std::stoi(argv[++i]);
        else if (a == "--symbols" && i+1 < argc) file = argv[++i];
    }

    if (file.empty()) 
        return 1;

    std::ifstream fd(file);

    if (!fd)
        return 1;

    std::vector<std::string> symbols;
    std::string line;
    while (std::getline(fd, line)) {
        symbols.push_back(line);
    }

    exchange::publisher::MarketDataPublisher publisher{md_ip, md_port};
    PublishingEngine                         engine{publisher, symbols};
    exchange::gateway::OrderEntryGateway     gateway{"Exchange", ouch_port, engine};

    std::cout << "[exchange_node] OUCH TCP  :" << ouch_port << "\n"
              << "[exchange_node] ITCH UDP -> " << md_ip << ":" << md_port << "\n"
              << "[exchange_node] Starting (blocks until Ctrl-C)...\n";

    gateway.run();
    return 0;

    // the OrderEntryGateway must push hft::WorkItem into
    // per connection ingress rings , and
    // an OrderExitGateway must drain the OUCH rings to sockets via a ConnRegistry.
    // Once those exist, replace `gateway.run()` above with:
    //
    //   using namespace exchange::sequencer;
    //   auto engines = build_engines(symbols);                 // K independent engines
    //   static std::array<hft::IngressRing,64> ingress;
    //   std::array<hft::PartitionRing,K>      partition;
    //   std::array<hft::OuchRing,K>      ouch;
    //   std::atomic<bool> running{true};
    //
    //   std::thread seq_t(sequencer_loop, ingress.data(), n_conn,
    //                     std::ref(partition), std::ref(running));
    //   std::vector<std::thread> workers;
    //   for (std::size_t p = 0; p < K; ++p)
    //       workers.emplace_back(worker_loop, std::ref(*engines[p]),
    //                            std::ref(partition[p]), std::ref(ouch[p]), std::ref(running));
    //   // OrderEntryGateway: accept loop → conn_loop(id, sock, ingress[id], reg)
    //   // OrderExitGateway:  drain ouch[*] → ConnRegistry.get(conn_id) → write
    //   // MarketDataPublisher: one ITCH event per trade (Maker leg)    
    //   //   join workers / seq_t on shutdown (running=false).
}
