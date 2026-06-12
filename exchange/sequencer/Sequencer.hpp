#pragma once

#include <array>
#include <atomic>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "publisher/ItchTranslate.hpp"
#include "hft/exchange_queue.hpp"
#include "matching/MatchingEngine.hpp"

namespace exchange::sequencer {
inline constexpr std::size_t K = 8;   // worker count 

inline uint64_t seq_symbol_int(const char* s) {
    uint64_t k;
    std::memcpy(&k, s, 8);
    return k;
}

inline uint64_t seq_mix(uint64_t k) {
    k ^= k >> 32;
    return (k * 0x9E3779B97F4A7C15ull) >> 32;
}
inline std::size_t partition_of(const char* stock8) {
    return seq_mix(seq_symbol_int(stock8)) % K;
}

inline std::array<char, 8> pad8(const std::string& s) {
    std::array<char, 8> b;
    std::memset(b.data(), ' ', 8);
    std::memcpy(b.data(), s.data(), std::min(s.size(), std::size_t{8}));
    return b;
}

using EngineArray = std::array<std::optional<exchange::matching::MatchingEngine>, K>;

inline EngineArray build_engines(const std::vector<std::string>& symbols) {
    std::array<std::vector<std::string>, K> by_part;
    for (const auto& s : symbols) {
        auto p = pad8(s);
        by_part[partition_of(p.data())].push_back(s);
    }
    EngineArray engines;
    for (std::size_t p = 0; p < K; ++p) engines[p].emplace(by_part[p]);
    return engines;
}

inline void sequencer_loop(hft::IngressRing* ingress, std::size_t n_conn,
                           std::array<hft::PartitionRing, K>& part,
                           std::atomic<bool>& running) {
    hft::SeqNo seq = 1;                     
    hft::WorkItem w;
    while (running.load(std::memory_order_relaxed)) {
        for (std::size_t c = 0; c < n_conn; ++c) {
            if (!ingress[c].try_pop(w)) continue;
            w.seq = seq++;               
            std::size_t p = partition_of(w.route_stock);
            while (!part[p].try_push(w) && running.load(std::memory_order_relaxed)) { /* spin */ }
        }
    }
}

inline void worker_loop(exchange::matching::MatchingEngine& engine,
                        hft::PartitionRing& in, hft::OuchRing& out,
                        hft::ItchRing& itch,
                        std::atomic<bool>& running) {
    hft::WorkItem w;
    auto push = [&](const hft::ResponseItem& r) {
        while (!out.try_push(r) && running.load(std::memory_order_relaxed)) {  }
    };
    while (running.load(std::memory_order_relaxed)) {
        if (!in.try_pop(w)) continue;
        MatchResult r;
        if (w.kind == 'O') engine.process_order(w.enter, w.conn_id, w.seq, r);
        else               engine.process_cancel_order(w.cancel, w.conn_id, w.seq, r);

        if (r.accepted)  push({w.conn_id, *r.accepted});
        for (const auto& f : r.executions) push({f.conn_id, f});   
        if (r.cancelled) push({w.conn_id, *r.cancelled});
        if (r.rejected)  push({w.conn_id, *r.rejected});

        hft::FixedVector<hft::ItchEvent,130> evs;
        exchange::publisher::translate_itch(r,w.seq,evs);

        for(const auto& e : evs){
            while(!itch.try_push(e) && running.load(std::memory_order_relaxed)){ }
        }
    }
}

}  // namespace exchange::sequencer
