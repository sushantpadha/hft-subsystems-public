// Standalone micro-benchmark: symbol -> book-index dispatch.
//
// Compares three implementations of the "given an 8-byte stock symbol, find its
// book slot" lookup that the matching engine does on every order:
//
//   A) std::unordered_map<std::string, size_t>   -- naive: string hash + node chase
//   B) std::unordered_map<uint64_t,    size_t>   -- integer key, still node-based
//   C) flat open-addressing table (mix + probe)  -- the engine's approach
//
// Not graded (perf measurement harness, AGENTS Exception 2). Build:
//   g++ -O3 -march=native -std=c++23 tests/bench_symbol_dispatch.cpp -o /tmp/bench && /tmp/bench

#include <cstdint>
#include <cstring>
#include <cstdio>
#include <vector>
#include <string>
#include <unordered_map>
#include <chrono>
#include <random>
#include <algorithm>

// ---- key helpers (mirror MatchingEngine.cpp) ------------------------------
static inline uint64_t symbol_int(const char* s) {
    uint64_t k;
    std::memcpy(&k, s, 8);
    return k;
}
static inline uint64_t mix(uint64_t k) {
    return (k * 0x9E3779B97F4A7C15ull) >> 32;
}

// ---- C: flat open-addressing table (same scheme as the engine) ------------
struct FlatTable {
    std::vector<uint64_t> keys;
    std::vector<size_t>   vals;
    size_t mask;
    explicit FlatTable(size_t cap) : keys(cap, 0), vals(cap, 0), mask(cap - 1) {}
    void insert(uint64_t key, size_t v) {
        size_t i = mix(key) & mask;
        while (keys[i] != 0) i = (i + 1) & mask;
        keys[i] = key; vals[i] = v;
    }
    size_t find(uint64_t key) const {
        size_t i = mix(key) & mask;
        while (keys[i] != 0) {
            if (keys[i] == key) return vals[i];
            i = (i + 1) & mask;
        }
        return (size_t)-1;
    }
};

// ---- timing ---------------------------------------------------------------
using Clock = std::chrono::steady_clock;

template <typename F>
static double time_ns_per_op(F&& fn, size_t ops) {
    auto t0 = Clock::now();
    fn();
    auto t1 = Clock::now();
    return std::chrono::duration<double, std::nano>(t1 - t0).count() / (double)ops;
}

int main() {
    const size_t N = 1000;          // symbols
    const size_t CAP = 2048;        // flat-table capacity (load factor ~0.49)
    const size_t LOOKUPS = 20'000'000;
    const int TRIALS = 7;

    // --- build the symbol universe: distinct random tickers, like real ones ---
    // Vary ALL positions (entropy across all bytes), 1-6 uppercase letters then
    // space-padded to 8 — mimics real tickers (AAPL, MSFT, ...). Using a fixed
    // prefix here would put all entropy in the high bytes and break multiplicative
    // hashing (see the SYM%05d clustering experiment).
    std::vector<std::string> names;      // 8-char padded names
    std::vector<uint64_t>     int_keys;
    names.reserve(N); int_keys.reserve(N);
    {
        std::mt19937_64 g(7);
        std::unordered_map<uint64_t, bool> seen;
        while (names.size() < N) {
            char buf[8];
            std::memset(buf, ' ', 8);
            int len = 1 + (int)(g() % 6);                 // 1..6 letters
            for (int j = 0; j < len; ++j) buf[j] = 'A' + (char)(g() % 26);
            uint64_t k = symbol_int(buf);
            if (seen.emplace(k, true).second) {            // keep distinct
                names.emplace_back(buf, 8);
                int_keys.push_back(k);
            }
        }
    }

    // --- populate all three structures ---
    std::unordered_map<std::string, size_t> umap_str;
    std::unordered_map<uint64_t,    size_t> umap_int;
    FlatTable flat(CAP);
    umap_str.reserve(N * 2);
    umap_int.reserve(N * 2);
    for (size_t i = 0; i < N; ++i) {
        umap_str[names[i]]    = i;
        umap_int[int_keys[i]] = i;
        flat.insert(int_keys[i], i);
    }

    // --- shuffled query stream (same order for every variant) ---
    std::vector<size_t> q(LOOKUPS);
    std::mt19937_64 rng(42);
    std::uniform_int_distribution<size_t> pick(0, N - 1);
    for (auto& x : q) x = pick(rng);

    auto best = [](std::vector<double>& v) {
        std::sort(v.begin(), v.end());
        return v.front();   // best (least-noisy) trial
    };

    volatile size_t sink = 0;   // defeat dead-code elimination
    std::vector<double> a, b, c;

    for (int t = 0; t < TRIALS; ++t) {
        // A: string-keyed unordered_map (must rebuild the 8-byte string per query,
        //    which is what a real caller holding raw wire bytes would do)
        a.push_back(time_ns_per_op([&]{
            size_t s = 0;
            for (size_t i = 0; i < LOOKUPS; ++i) {
                const std::string& nm = names[q[i]];
                s += umap_str.find(nm)->second;
            }
            sink = s;
        }, LOOKUPS));

        // B: integer-keyed unordered_map
        b.push_back(time_ns_per_op([&]{
            size_t s = 0;
            for (size_t i = 0; i < LOOKUPS; ++i)
                s += umap_int.find(int_keys[q[i]])->second;
            sink = s;
        }, LOOKUPS));

        // C: flat open-addressing
        c.push_back(time_ns_per_op([&]{
            size_t s = 0;
            for (size_t i = 0; i < LOOKUPS; ++i)
                s += flat.find(int_keys[q[i]]);
            sink = s;
        }, LOOKUPS));
    }

    double na = best(a), nb = best(b), nc = best(c);
    std::printf("\n  %zu symbols, %zu lookups/trial, %d trials (best shown)\n\n",
                N, LOOKUPS, TRIALS);
    std::printf("  %-34s %8.2f ns/lookup   (%.2fx)\n", "A) unordered_map<string>",  na, na / nc);
    std::printf("  %-34s %8.2f ns/lookup   (%.2fx)\n", "B) unordered_map<uint64>",  nb, nb / nc);
    std::printf("  %-34s %8.2f ns/lookup   (1.00x baseline)\n", "C) flat open-addressing",   nc);
    std::printf("\n  (sink=%zu)\n", (size_t)sink);
    return 0;
}
