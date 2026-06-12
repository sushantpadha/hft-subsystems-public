# Section 6 — Sequencer + Sharded Workers + Egress (full implementation plan)

The engine (Sections 0–5) is done and proven: single-threaded, lock-free, `seq`-derived
IDs, taker+maker fills, TSan-clean. Section 6 wires **K copies of it** behind a sequencer
and rings. This is orchestration/plumbing — mostly node + Group-3 area, **not** the graded
engine.

## 0. Topology + invariants

```
conn 0 ─┐ ingress[0] (SPSC)
conn 1 ─┤ ingress[1]            ┌───────────┐  partition[p] (SPSC)   ┌─ worker 0 ─┐ ouch[0]/itch[0]
  ...   ├─ ... ─────────────→   │ SEQUENCER  │ ───────────────────→  │ engine_[0] │ ─────────┐
conn k ─┘ ingress[k]            │ 1 thread   │  stamp seq, route by  │  ...        │          │
                                │            │  symbol→partition     │ worker K-1  │ ouch/itch│
                                └───────────┘                        └────┬────────┘          │
                                                                          │ OUCH×K  ITCH×K     │
                                                                ┌─────────┴──────┐  ┌──────────┴─┐
                                                                │ EXIT GATEWAY    │  │ MD PUBLISHER│
                                                                │ drain K, route  │  │ drain K,    │
                                                                │ by conn_id      │  │ stamp seqno │
                                                                └─────────────────┘  └─────────────┘
```

**Invariants to preserve:**
- Each **symbol** lives in exactly one partition → one worker → one engine instance. Never
  touched by two threads. (This is why it's lock-free.)
- The **sequencer is the only place `seq` is assigned** — single thread, so a plain
  `uint64_t seq_ = 1;` counter (no atomic needed; one producer).
- Within a partition, the worker processes in `seq` order → per-symbol determinism + replay.
- All rings are **SPSC** (one producer, one consumer each). No ring is shared by two
  producers or two consumers.

---

## 1. New files
| File | Purpose | Owner |
|---|---|---|
| `common/include/hft/exchange_queue.hpp` | `WorkItem`, `ResponseItem`, `ConnId` ring aliases | common |
| `exchange/gateway/ConnRegistry.hpp` | `conn_id → SocketHandle` | G3 |
| `exchange/gateway/OrderExitGateway.{hpp,cpp}` | drain OUCH egress → sockets | G3 |
| `exchange/sequencer/Sequencer.{hpp,cpp}` (or fold into main) | sequencer + worker loops | node/G3 |
| `exchange/main.cpp` | wire everything, spawn threads | node plumbing |
| OEG `OrderEntryGateway.{hpp,cpp}` | becomes ingress producer | G3 |

---

## 2. Shared types — `common/include/hft/exchange_queue.hpp`

```cpp
#pragma once
#include <variant>
#include "hft/ouch_42.hpp"
#include "hft/spsc_ring_buffer.hpp"
#include "hft/interfaces/matching_engine.hpp"   // Accept/Fill/Cancel/Reject
#include "hft/types.hpp"                          // ConnId, SeqNo

namespace hft {

struct WorkItem {
    ConnId conn_id{};
    SeqNo  seq{};                       // 0 until the sequencer stamps it
    char   kind{};                      // 'O' enter, 'X' cancel
    union {
        protocol::ouch42::EnterOrderMessage  enter;
        protocol::ouch42::CancelOrderMessage cancel;
    };
    WorkItem() : conn_id(0), seq(0), kind(0), enter{} {}
};

struct ResponseItem {
    ConnId conn_id{};
    std::variant<Accept, Fill, Cancel, Reject> msg{};
};

inline constexpr std::size_t kIngressDepth   = 1024;   // power of two
inline constexpr std::size_t kPartitionDepth = 1024;
inline constexpr std::size_t kEgressDepth    = 4096;

using IngressRing   = SpscRingBuffer<WorkItem,     kIngressDepth>;
using PartitionRing = SpscRingBuffer<WorkItem,     kPartitionDepth>;
using OuchRing      = SpscRingBuffer<ResponseItem, kEgressDepth>;
// ITCH ring element TBD by G4's feed types; use a tagged struct carrying seq + the ITCH msg.

}  // namespace hft
```
**Rings are non-movable** (atomics) → store in `std::array`, never `std::vector` (no realloc).

---

## 3. Startup — partition the symbol universe into K engines

```cpp
inline constexpr std::size_t K = 8;     // worker/partition count (≈ cores)

std::size_t partition_of(const char* stock8) {
    return mix(symbol_int(stock8)) % K;   // reuse the engine's mixer (expose it, or dup)
}

// At startup, group the configured symbols by partition, build one engine per group:
std::array<std::optional<exchange::matching::MatchingEngine>, K> engines;
{
    std::array<std::vector<std::string>, K> by_part;
    for (auto& sym : all_symbols) by_part[partition_of(pad8(sym).data())].push_back(sym);
    for (std::size_t p = 0; p < K; ++p) engines[p].emplace(by_part[p]);   // engine owns its symbols
}
```
Each `engines[p]` only knows its partition's symbols; its internal `find_sym` dispatch holds
only those. A worker only ever calls `engines[p]`.

> `partition_of` and the engine's per-book `find_sym` use the **same** mixer but for
> different purposes (which worker vs which book). Keep them consistent so an order and its
> book land in the same partition.

---

## 4. `ConnRegistry` (`conn_id → SocketHandle`)
```cpp
class ConnRegistry {
public:
    void add(hft::ConnId id, SocketHandle s) { std::lock_guard l(m_); map_[id] = s; }
    bool get(hft::ConnId id, SocketHandle& out) {
        std::lock_guard l(m_); auto it = map_.find(id);
        if (it == map_.end()) return false; out = it->second; return true;
    }
    void remove(hft::ConnId id) { std::lock_guard l(m_); map_.erase(id); }
private:
    std::mutex m_;                                  // mutates only on connect/disconnect — cheap
    std::unordered_map<hft::ConnId, SocketHandle> map_;
};
```

---

## 5. Ingress — Order Entry Gateway (producer)
Per-connection thread, read-only, pushes to *its own* ingress ring:
```cpp
void conn_loop(hft::ConnId id, SocketHandle sock, hft::IngressRing& ring, ConnRegistry& reg) {
    reg.add(id, sock);
    for (;;) {
        char t;
        if (!read_exact(sock, &t, 1)) break;
        hft::WorkItem w; w.conn_id = id; w.kind = t;
        if (t == 'O')      { if (!read_exact(sock, &w.enter,  sizeof(w.enter)))  break; }
        else if (t == 'X') { if (!read_exact(sock, &w.cancel, sizeof(w.cancel))) break; }
        else continue;
        while (!ring.try_push(w)) { /* backpressure: spin (don't drop order entry) */ }
    }
    reg.remove(id);
}
```
`conn_id` = the connection's index (0..N-1); it also indexes `ingress[conn_id]`.

---

## 6. Sequencer (single thread — the canonical order)
```cpp
void sequencer_loop(std::array<hft::IngressRing, N>& ingress, std::size_t n_conn,
                    std::array<hft::PartitionRing, K>& part) {
    hft::SeqNo seq = 1;                         // plain counter — single producer
    hft::WorkItem w;
    for (;;) {
        for (std::size_t c = 0; c < n_conn; ++c) {
            if (!ingress[c].try_pop(w)) continue;
            w.seq = seq++;                       // assign global order HERE, once
            const char* stock = (w.kind=='O') ? w.enter.stock : /* cancel: see note */ nullptr;
            std::size_t p = stock ? partition_of(stock) : partition_for_cancel(w);
            while (!part[p].try_push(w)) { /* spin */ }
        }
    }
}
```
**Cancel routing note:** `CancelOrderMessage` carries only a token, no stock — so the
sequencer can't `partition_of` it. Options: (a) the OEG includes the stock in the cancel
WorkItem (cleanest — it knows the order); (b) a side map `token → partition`; (c) broadcast
cancel to all partitions and let the owning engine handle it (wasteful). **Pick (a).**

---

## 7. Worker (one per partition) — drain → engine → egress
```cpp
void worker_loop(std::size_t p, hft::PartitionRing& in,
                 exchange::matching::MatchingEngine& engine,
                 hft::OuchRing& ouch, ItchRing& itch) {
    hft::WorkItem w;
    for (;;) {
        if (!in.try_pop(w)) continue;
        MatchResult r;
        if (w.kind=='O') engine.process_order (w.enter,  w.conn_id, w.seq, r);
        else             engine.process_cancel_order(w.cancel, w.conn_id, w.seq, r);

        // OUCH egress — one ResponseItem per message, routed by conn:
        if (r.accepted)  while(!ouch.try_push({w.conn_id, *r.accepted})) {}
        for (auto& f : r.executions)
                         while(!ouch.try_push({f.conn_id, f})) {}     // taker→submitter, maker→owner
        if (r.cancelled) while(!ouch.try_push({w.conn_id, *r.cancelled})) {}
        if (r.rejected)  while(!ouch.try_push({w.conn_id, *r.rejected})) {}

        // ITCH egress — ONE event per trade (dedup the two legs by match_id):
        if (r.accepted /* and it rested */) push_itch_add(itch, *r.accepted, w.seq);
        for (auto& f : r.executions)
            if (f.role == hft::LiquidityRole::Maker)   // exactly one maker leg per trade
                push_itch_exec(itch, f, w.seq);        // ITCH OrderExecuted refs the resting order
        if (r.cancelled) push_itch_cancel(itch, *r.cancelled, w.seq);
    }
}
```
**Dedup rule:** emit one ITCH `OrderExecuted` per trade — iterate fills, emit only on the
**Maker** leg (there's exactly one per trade), using `maker.order_reference_number` (the
resting order) as the ITCH ref, per ITCH semantics. The two OUCH legs still both go out.

---

## 8. Exit Gateway (OUCH consumer) — only writer to client sockets
```cpp
void exit_loop(std::array<hft::OuchRing, K>& ouch, ConnRegistry& reg) {
    hft::ResponseItem item; std::array<std::byte,256> buf;
    for (;;) {
        for (std::size_t p = 0; p < K; ++p) {
            if (!ouch[p].try_pop(item)) continue;
            SocketHandle s;
            if (!reg.get(item.conn_id, s)) continue;        // client gone
            std::size_t n = encode_ouch(item.msg, buf);      // variant → wire bytes
            write_all(s, buf.data(), n);
        }
    }
}
```
`encode_ouch` = `std::visit` over the variant calling the right `ouch_codec` encoder.

---

## 9. MD Publisher (ITCH consumer)
Drains K ITCH rings, stamps the monotonic feed seqno on drain, sends UDP. Reuse the
translation logic currently in `main.cpp`'s `PublishingEngine` (AddOrder / OrderExecuted /
Cancel). Per-symbol feed order is guaranteed (one partition per symbol); if you want a
globally seq-ordered feed, order by the carried `w.seq` before stamping (optional polish).

---

## 10. `main.cpp` wiring + lifecycle
```cpp
ConnRegistry reg;
std::array<hft::IngressRing, N>   ingress;       // N = max conns
std::array<hft::PartitionRing, K> partition;
std::array<hft::OuchRing, K>      ouch;
std::array<ItchRing, K>           itch;
auto engines = build_engines(symbols);           // §3

std::thread seq_t(sequencer_loop, std::ref(ingress), n_conn, std::ref(partition));
std::vector<std::thread> workers;
for (std::size_t p=0;p<K;++p)
    workers.emplace_back(worker_loop, p, std::ref(partition[p]),
                         std::ref(*engines[p]), std::ref(ouch[p]), std::ref(itch[p]));
std::thread exit_t(exit_loop, std::ref(ouch), std::ref(reg));
std::thread pub_t(publisher_loop, std::ref(itch), std::ref(publisher));
// OEG accept loop spawns a conn_loop per accepted connection, handing it ingress[id].
```

---

## 11. Backpressure + shutdown
- **Order entry ring full** → **spin** (never silently drop a client order). If sustained,
  it means the sequencer/worker can't keep up — log it.
- **ITCH ring full** → drop + log is acceptable (feed has gap recovery), or spin.
- **Shutdown:** a `std::atomic<bool> running` checked in every loop; join in reverse order
  (conns → sequencer → workers → exit/pub). Drain remaining items before exit if you want
  clean teardown.

---

## 12. Determinism / what to claim
- **Per-symbol replay-deterministic:** each symbol's events flow through one partition in
  `seq` order; replay the partition's input log → identical output. ✅
- **Global order** is defined by `seq` (assigned at the sequencer). Cross-symbol *wall-clock*
  interleaving varies, but no symbol's *outcome* does — the property that matters.
- **Lock-free:** no shared mutable state across workers; IDs derived from `seq`. Demo: run
  workers under TSan → 0 races (you already showed this for independent engines).

---

## 13. Tests (Section 7)
- **Sharded determinism:** scripted multi-symbol input fed through the sequencer twice →
  identical per-partition `MatchResult` streams.
- **End-to-end round trip:** push WorkItems → assert ResponseItems land on the right
  `conn_id` (taker vs maker on different conns).
- **Parallel under load + TSan:** N conns, K workers, full pipeline → 0 races, all accepted.
- **Cancel routing:** cancel carries stock (per §6) → reaches the right partition.

---

## 14. Ownership
- **Engine (done, yours):** unchanged — workers just call it.
- **G3 / node:** rings, sequencer, workers, OEG producer, Exit Gateway, ConnRegistry, main wiring.
- **G4:** ITCH publisher drain + UDP (reuse existing translation).
- **common/:** `exchange_queue.hpp` types — freeze with G3/G4.

---

## 15. Build order (smallest safe steps)
1. `exchange_queue.hpp` (types compile standalone).
2. `build_engines` partitioning + a unit test that an order routes to the right engine.
3. Sequencer + one worker + ingress/partition rings; feed WorkItems manually, assert OUCH
   ResponseItems (no sockets yet).
4. Exit Gateway + ConnRegistry with a loopback socket; assert bytes reach the right conn.
5. ITCH publisher drain (reuse `main.cpp` translation; per-trade dedup).
6. OEG → ingress producer; full `exchange_node` builds + the gateway passes `conn_id`/`seq`.
7. Section 7 tests (determinism, round-trip, TSan under load).

## Key gotchas (don't lose these)
- **Cancel needs the stock** to route — put it in the cancel WorkItem at the OEG (§6).
- **Rings non-movable** → `std::array`, fixed sizes, never resize.
- **`seq` from a plain counter** (single sequencer thread) — atomic only if you ever split
  the sequencer (don't).
- **ITCH dedup**: one event per trade (emit on Maker leg), even though OUCH emits two legs.
- **conn_id == ingress index**; cap N (max conns) as a power-of-two array size.
- **Each symbol → exactly one partition/engine** — the entire lock-free story depends on it.
