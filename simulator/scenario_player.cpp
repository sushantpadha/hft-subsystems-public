// scenario_player: replays a signal scenario from a JSON file as ITCH 5.0
// UDP datagrams, framed with MoldUdpLiteHeader (see hft/protocol/itch_codec.hpp).
//
// Usage:
//   scenario_player <scenario.json> [--ip 127.0.0.1] [--base-port 12345]
//                                   [--deterministic] [--loop]
//
// Modes:
//   Live (default)  — events emitted at wall-clock offsets given by t_ms.
//   Deterministic   — events emitted as fast as possible; use for golden tests.
//
// Multi-venue: port A = base-port, port B = base-port+1, etc.

#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <cmath>
#include <chrono>
#include <thread>
#include <unordered_map>
#include <algorithm>
#include <memory>
#include <array>
#include <nlohmann/json.hpp>

#include "hft/itch_50.hpp"
#include "hft/endian.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/net/udp.hpp"

using json = nlohmann::json;
using namespace hft::protocol::itch50;
using namespace hft::common;
using Clock = std::chrono::steady_clock;

static uint32_t to_ticks(double price) {
    return static_cast<uint32_t>(std::round(price * 10000.0));
}

static void pad_symbol(char* dest, const std::string& sym) {
    std::memset(dest, ' ', 8);
    std::memcpy(dest, sym.c_str(), std::min<size_t>(sym.size(), 8));
}

struct BookOrder {
    uint64_t ref;
    char     side;
    uint32_t price_ticks;
    uint32_t qty;
};

struct VenueStream {
    hft::net::UdpSender sender;
    uint64_t            next_seq{1};
    uint64_t            next_ref{1001};
    std::unordered_map<uint64_t, BookOrder>   orders;
    std::unordered_map<std::string, uint64_t> ids;

    explicit VenueStream(const std::string& ip, int port)
        : sender{ip, static_cast<uint16_t>(port)} {}

    void reset() { orders.clear(); ids.clear(); next_ref = 1001; }

    void send_msg(char msg_type, const void* body, size_t body_len) {
        std::array<std::byte, 512> datagram{};
        const auto body_span = std::span{
            reinterpret_cast<const std::byte*>(body), body_len};
        const size_t n = frame(msg_type, body_span, next_seq++, datagram);
        sender.send({datagram.data(), n});
    }

    uint64_t add_order(char side, double price_d, uint32_t qty,
                       const std::string& sym, const std::string& label = "") {
        const uint64_t ref = next_ref++;
        AddOrderMessage msg{};
        msg.order_reference_number = swap64(ref);
        msg.buy_sell_indicator     = side;
        msg.shares                 = swap32(qty);
        pad_symbol(msg.stock, sym);
        msg.price                  = swap32(to_ticks(price_d));
        send_msg('A', &msg, sizeof(msg));
        orders[ref] = {ref, side, to_ticks(price_d), qty};
        if (!label.empty()) ids[label] = ref;
        return ref;
    }

    int aggressive(char aggressor_side, uint32_t qty) {
        char resting = (aggressor_side == 'B') ? 'S' : 'B';
        std::vector<BookOrder*> candidates;
        for (auto& [r, o] : orders)
            if (o.side == resting) candidates.push_back(&o);
        std::sort(candidates.begin(), candidates.end(), [&](BookOrder* a, BookOrder* b) {
            return (resting == 'S') ? (a->price_ticks < b->price_ticks)
                                    : (a->price_ticks > b->price_ticks);
        });
        int execs = 0;
        for (BookOrder* o : candidates) {
            if (qty == 0) break;
            const uint32_t fill = std::min(qty, o->qty);
            OrderExecutedMessage msg{};
            msg.order_reference_number = swap64(o->ref);
            msg.executed_shares        = swap32(fill);
            msg.match_number           = swap64(next_ref++);
            send_msg('E', &msg, sizeof(msg));
            o->qty -= fill; qty -= fill;
            if (o->qty == 0) orders.erase(o->ref);
            ++execs;
        }
        if (qty > 0)
            std::cerr << "[scenario_player] Warning: " << qty << " shares unfilled\n";
        return execs;
    }

    void cancel(const std::string& label) {
        auto it = ids.find(label);
        if (it == ids.end()) { std::cerr << "[scenario_player] Unknown id: " << label << "\n"; return; }
        auto oit = orders.find(it->second);
        if (oit == orders.end()) return;
        OrderCancelMessage msg{};
        msg.order_reference_number = swap64(oit->second.ref);
        msg.canceled_shares        = swap32(oit->second.qty);
        send_msg('D', &msg, sizeof(msg));
        orders.erase(oit);
        ids.erase(it);
    }
};

int main(int argc, char** argv) {
    std::string scenario_file;
    std::string ip        = "127.0.0.1";
    int         base_port = 12345;
    bool        deterministic = false;
    bool        loop          = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--ip"        && i+1 < argc) ip        = argv[++i];
        else if (a == "--base-port" && i+1 < argc) base_port = std::stoi(argv[++i]);
        else if (a == "--deterministic")            deterministic = true;
        else if (a == "--loop")                     loop = true;
        else if (a[0] != '-')                       scenario_file = a;
    }

    if (scenario_file.empty()) {
        std::cerr << "Usage: scenario_player <scenario.json> "
                     "[--ip 127.0.0.1] [--base-port 12345] "
                     "[--deterministic] [--loop]\n";
        return 1;
    }

    std::ifstream f(scenario_file);
    if (!f) { std::cerr << "Cannot open: " << scenario_file << "\n"; return 1; }
    const json j = json::parse(f);

    const std::string scenario_name = j.value("scenario", scenario_file);
    const std::string symbol        = j.value("symbol", "SYM");

    std::unordered_map<std::string, std::unique_ptr<VenueStream>> venues;
    if (j.contains("venues")) {
        for (auto& v : j["venues"]) {
            const std::string name = v.value("name", "A");
            const int offset       = v.value("port_offset", 0);
            venues[name] = std::make_unique<VenueStream>(ip, base_port + offset);
            std::cout << "[scenario_player] Venue " << name
                      << " -> " << ip << ":" << (base_port + offset) << "\n";
        }
    } else {
        venues["A"] = std::make_unique<VenueStream>(ip, base_port);
        std::cout << "[scenario_player] Venue A -> " << ip << ":" << base_port << "\n";
    }

    auto get_venue = [&](const json& ev) -> VenueStream& {
        return *venues.at(ev.value("venue", "A"));
    };

    auto run_once = [&]() {
        for (auto& [name, vs] : venues) vs->reset();

        if (j.contains("baseline_book")) {
            int n_asks = 0, n_bids = 0;
            for (auto& [name, vs] : venues) {
                for (auto& lvl : j["baseline_book"].value("asks", json::array()))
                    { vs->add_order('S', lvl[0].get<double>(), lvl[1].get<uint32_t>(), symbol); ++n_asks; }
                for (auto& lvl : j["baseline_book"].value("bids", json::array()))
                    { vs->add_order('B', lvl[0].get<double>(), lvl[1].get<uint32_t>(), symbol); ++n_bids; }
            }
            const int nv = static_cast<int>(venues.size());
            std::cout << "[scenario_player] Baseline: " << n_asks/nv
                      << " asks, " << n_bids/nv << " bids per venue\n";
        }

        std::cout << "[scenario_player] Playing: " << scenario_name
                  << (deterministic ? " (deterministic)" : " (live)") << "\n";

        const Clock::time_point start = Clock::now();
        int total = 0;

        for (auto& ev : j["events"]) {
            if (!deterministic)
                std::this_thread::sleep_until(start + std::chrono::milliseconds(ev.value("t_ms", 0)));

            const std::string type  = ev.value("type", "");
            VenueStream&      vs    = get_venue(ev);
            const std::string sym   = ev.value("symbol", symbol);
            const std::string label = ev.value("id", "");

            if (type == "add_order") {
                const char   side  = ev.value("side", "B") == std::string("B") ? 'B' : 'S';
                vs.add_order(side, ev.value("price", 0.0), ev.value("qty", 0u), sym, label);
                std::cout << "[scenario_player]   t=" << ev.value("t_ms",0)
                          << "ms  add_order " << side << " " << ev.value("price",0.0)
                          << " x" << ev.value("qty",0u)
                          << (label.empty() ? "" : "  id="+label) << "\n";
                ++total;
            } else if (type == "aggressive") {
                const char   side = ev.value("side", "B") == std::string("B") ? 'B' : 'S';
                const int n = vs.aggressive(side, ev.value("qty", 0u));
                std::cout << "[scenario_player]   t=" << ev.value("t_ms",0)
                          << "ms  aggressive " << side << " x" << ev.value("qty",0u)
                          << "  (" << n << " exec(s))\n";
                total += n;
            } else if (type == "cancel") {
                vs.cancel(label);
                std::cout << "[scenario_player]   t=" << ev.value("t_ms",0)
                          << "ms  cancel  id=" << label << "\n";
                ++total;
            } else {
                std::cerr << "[scenario_player] Unknown event type: " << type << "\n";
            }
        }
        std::cout << "[scenario_player] Done. Emitted " << total << " ITCH message(s).\n";
    };

    do { run_once(); } while (loop);
    return 0;
}
