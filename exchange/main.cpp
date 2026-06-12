// exchange_node: boots the Exchange Cage as a single OS process.
//
// Sharded-sequencer pipeline:
//   N conn threads (OEG) -> ingress rings -> sequencer -> K partition rings
//   -> K worker threads (one MatchingEngine each) -> OUCH rings -> Exit Gateway -> sockets
//                                                  \-> ITCH rings -> Publisher -> UDP
//
// All node plumbing here is not graded. Assessed work:
//   exchange/matching/MatchingEngine.cpp      (Group 2)
//   exchange/gateway/*.cpp                     (Group 3)
//   exchange/publisher/MarketDataPublisher.cpp (Group 4)

#include <iostream>
#include <string>
#include <fstream>
#include <array>
#include <atomic>
#include <thread>
#include <vector>

#include "matching/MatchingEngine.hpp"
#include "gateway/OrderEntryGateway.hpp"
#include "gateway/OrderExitGateway.hpp"
#include "gateway/ConnRegistry.hpp"
#include "publisher/MarketDataPublisher.hpp"
#include "publisher/PublisherLoop.hpp"
#include "sequencer/Sequencer.hpp"

namespace seq = exchange::sequencer;

// Ring storage is large (~MBs) and the rings are non-movable (atomics) — keep it
// in static storage, never on the stack and never in a std::vector.
static constexpr std::size_t K         = seq::K;     // matching partitions/workers
static constexpr std::size_t kMaxConns = 64;         // ingress slots (power of two)

static std::array<hft::IngressRing,   kMaxConns> g_ingress;
static std::array<hft::PartitionRing, K>         g_partition;
static std::array<hft::OuchRing,      K>         g_ouch;
static std::array<hft::ItchRing,      K>         g_itch;

int main(int argc, char** argv) {
    std::string md_ip = "127.0.0.1";
    int md_port = 12346;
    int ouch_port = 9001;
    std::string file;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--ouch-port" && i+1 < argc) ouch_port = std::stoi(argv[++i]);
        else if (a == "--md-ip"     && i+1 < argc) md_ip     = argv[++i];
        else if (a == "--md-port"   && i+1 < argc) md_port   = std::stoi(argv[++i]);
        else if (a == "--symbols"   && i+1 < argc) file      = argv[++i];
    }
    if (file.empty()) { std::cerr << "need --symbols <file>\n"; return 1; }

    std::ifstream fd(file);
    if (!fd) { std::cerr << "cannot open symbols file\n"; return 1; }
    std::vector<std::string> symbols;
    for (std::string line; std::getline(fd, line); )
        if (!line.empty()) symbols.push_back(line);

    // --- build the pipeline ---------------------------------------------------
    exchange::publisher::MarketDataPublisher publisher{md_ip, md_port};
    exchange::gateway::ConnRegistry          reg;
    auto engines = seq::build_engines(symbols);          // K independent engines (partitioned)
    std::atomic<bool> running{true};

    // sequencer: drains all ingress rings, stamps SeqNo, routes by symbol -> partition
    std::thread seq_t([&]{
        seq::sequencer_loop(g_ingress.data(), kMaxConns, g_partition, running);
    });

    // K matching workers: each owns one engine + its partition/ouch/itch rings
    std::vector<std::thread> workers;
    for (std::size_t p = 0; p < K; ++p) {
        workers.emplace_back([&, p]{
            seq::worker_loop(*engines[p], g_partition[p], g_ouch[p], g_itch[p], running);
        });
    }

    // publisher: single consumer of all ITCH rings -> monotonic seqno -> UDP
    std::thread pub_t([&]{
        exchange::publisher::publisher_loop(g_itch, publisher, running);
    });

    // exit gateway: single writer to client sockets, drains the OUCH rings
    exchange::gateway::OrderExitGateway exit_gw{g_ouch.data(), K, reg, running};
    std::thread exit_t([&]{ exit_gw.run(); });

    // entry gateway: TCP accept loop -> per-conn threads push WorkItems into ingress
    exchange::gateway::OrderEntryGateway gateway{"Exchange", ouch_port,
                                                 g_ingress.data(), kMaxConns, reg};

    std::cout << "[exchange_node] OUCH TCP  :" << ouch_port << "\n"
              << "[exchange_node] ITCH UDP -> " << md_ip << ":" << md_port << "\n"
              << "[exchange_node] " << K << " workers, " << symbols.size()
              << " symbols. Starting (blocks until Ctrl-C)...\n";

    gateway.run();   // blocks (accept loop)

    // shutdown (reached if run() returns)
    running = false;
    seq_t.join();
    for (auto& t : workers) t.join();
    pub_t.join();
    exit_t.join();
    return 0;
}
