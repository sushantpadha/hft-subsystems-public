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

#include "matching/MatchingEngine.hpp"
#include "gateway/OrderEntryGateway.hpp"
#include "publisher/MarketDataPublisher.hpp"

namespace ouch42 = hft::protocol::ouch42;
namespace itch50 = hft::protocol::itch50;

// ---------------------------------------------------------------------------
// Node-plumbing only — not graded, AI-allowed.
//
// After every process_order call, forwards the execution result to the
// MarketDataPublisher so the ITCH feed reflects the match.
// ---------------------------------------------------------------------------
struct PublishingEngine : public hft::IMatchingEngine {
    exchange::matching::MatchingEngine real;
    exchange::publisher::MarketDataPublisher& pub;

    explicit PublishingEngine(exchange::publisher::MarketDataPublisher& p) : pub(p) {}

    void process_order(
        const ouch42::EnterOrderMessage& order,
        MatchResult& out_result
    ) override {
        real.process_order(order, out_result);

        // Convert the OUCH execution report (for the client) into the ITCH
        // OrderExecuted event (for the market-data feed). ITCH identifies the
        // resting order by exchange-assigned order_reference_number (from the
        // accept message), not by the client's user_order_token.

        if (out_result.accepted) {
            for (auto out_exec : out_result.executions) {
                itch50::OrderExecutedMessage itch_exec{};
                itch_exec.order_reference_number = out_result.accepted->order_reference_number;
                itch_exec.executed_shares        = out_exec.executed_shares;
                itch_exec.match_number           = out_exec.match_number;
                pub.publish_execution(itch_exec);
            }
        }
    }

    void process_cancel_order(
        const ouch42::CancelOrderMessage& order,
        MatchResult& out_result
    ) override {
        real.process_cancel_order(order, out_result);
    }

    void process_replace_order(
        const ouch42::ReplaceOrderMessage& order,
        MatchResult& out_result
    ) override {
        real.process_replace_order(order, out_result);
    }
};

int main(int argc, char** argv) {
    std::string md_ip    = "127.0.0.1";
    int         md_port  = 12346;
    int         ouch_port = 9001;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--ouch-port" && i+1 < argc) ouch_port = std::stoi(argv[++i]);
        else if (a == "--md-ip"     && i+1 < argc) md_ip     = argv[++i];
        else if (a == "--md-port"   && i+1 < argc) md_port   = std::stoi(argv[++i]);
    }

    exchange::publisher::MarketDataPublisher publisher{md_ip, md_port};
    PublishingEngine                         engine{publisher};
    exchange::gateway::OrderEntryGateway     gateway{"Exchange", ouch_port, engine};

    std::cout << "[exchange_node] OUCH TCP  :" << ouch_port << "\n"
              << "[exchange_node] ITCH UDP -> " << md_ip << ":" << md_port << "\n"
              << "[exchange_node] Starting (blocks until Ctrl-C)...\n";

    gateway.run();
    return 0;
}
