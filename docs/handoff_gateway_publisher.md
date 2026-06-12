# Handoff — Sequencer Migration: what Groups 3 & 4 need to do

**From:** Group 2 (matching engine)
**To:** Group 3 (Order Entry/Exit Gateway) + Group 4 (MD Publisher)
**Why:** we moved the exchange cage to a **single-sequencer + sharded-worker** model.
The matching engine + the queue/sequencer scaffolding are done; the gateways and the
ITCH egress need to be adapted to it.

Full design: `docs/sharded_sequencer_impl.md` + `docs/section6_sequencer_workers.md`.

---

## 0. TL;DR — the new data path

```
conn threads ─push→ ingress[conn] ─→ SEQUENCER ─→ partition[p] ─→ worker p ─→ ouch[p] ─→ EXIT GW ─→ socket
 (OEG, G3)          (SPSC ring)      (stamps seq,   (SPSC)        (engine_p)   (SPSC)     (G3)
                                      routes by sym)                            └─→ itch[p] ─→ PUBLISHER (G4)
```

- **OEG (G3):** read-only. Read an OUCH message, wrap it in a `WorkItem` (with `conn_id`
  and `route_stock`), push to that connection's ingress ring. **No more calling the
  engine; no replies.**
- **Sequencer + workers (DONE, node):** assign global order, run K independent engines.
- **Exit Gateway (G3, new):** the *only* writer to client sockets — drains OUCH rings,
  routes by `conn_id`.
- **Publisher (G4):** drains ITCH rings, stamps feed seqno, sends UDP.

---

## 1. ⚠️ Immediate build blocker (fix first)

`exchange_node` does **not compile right now**. `exchange/gateway/OrderEntryGateway.cpp`
lines ~117 and ~128 call the **old** signatures:

```cpp
engine.process_order(order, out_result);          // OLD — no longer exists
engine.process_cancel_order(order, out_result);   // OLD
```

The `IMatchingEngine` contract changed (in `common/`) to:
```cpp
void process_order(const EnterOrderMessage&, hft::ConnId conn_id, hft::SeqNo seq, MatchResult&);
void process_cancel_order(const CancelOrderMessage&, hft::ConnId conn_id, hft::SeqNo seq, MatchResult&);
```
**Minimal unblock** (if you want the old synchronous model to build while you do the full
migration): pass a per-connection `conn_id` and a local incrementing `seq`. But the real
fix is §2 — in the sequencer model the OEG **doesn't call the engine at all**.

---

## 2. Group 3 — Order Entry Gateway → ingress producer

Stop calling the engine. Per connection: read → build `WorkItem` → push to its ring.

```cpp
#include "hft/exchange_queue.hpp"

void connection_loop(hft::ConnId conn_id, SocketHandle sock,
                     hft::IngressRing& ring, ConnRegistry& reg) {
    reg.add(conn_id, sock);                       // register for the Exit GW
    for (;;) {
        char type;
        if (!read_exact(sock, &type, 1)) break;   // disconnect
        hft::WorkItem w;
        w.conn_id = conn_id;
        w.kind    = type;                         // 'O' or 'X'
        if (type == 'O') {
            if (!read_exact(sock, &w.enter, sizeof(w.enter))) break;
            std::memcpy(w.route_stock, w.enter.stock, 8);          // route by symbol
        } else if (type == 'X') {
            if (!read_exact(sock, &w.cancel, sizeof(w.cancel))) break;
            // CancelOrderMessage has NO stock — you must supply the symbol for routing.
            // Look it up from the original order (you tracked it) or your token map, and:
            std::memcpy(w.route_stock, /* that order's 8-byte stock */, 8);
        } else continue;
        while (!ring.try_push(w)) { /* spin — never silently drop order entry */ }
    }
    reg.remove(conn_id);
}
```

**Key obligations for G3:**
- `conn_id` = the connection's index (0..maxConns-1); it also indexes `ingress[conn_id]`.
- **Fill `route_stock` for BOTH enters and cancels.** Cancels carry only a token, so you
  must resolve the cancelled order's symbol on the gateway side (track token→symbol when
  you forward the original order). Without this the sequencer can't route the cancel.
- The OEG never writes to the socket anymore.

### Group 3 — Order Exit Gateway (new, single consumer = only socket writer)
```cpp
void exit_loop(std::array<hft::OuchRing, K>& ouch, ConnRegistry& reg,
               std::atomic<bool>& running) {
    hft::ResponseItem item;
    std::array<std::byte, 256> buf;
    while (running) {
        for (std::size_t p = 0; p < K; ++p) {
            if (!ouch[p].try_pop(item)) continue;
            SocketHandle s;
            if (!reg.get(item.conn_id, s)) continue;          // client gone
            std::size_t n = encode_ouch(item.msg, buf);        // std::visit → ouch_codec encoder
            write_all(s, buf.data(), n);
        }
    }
}
```
`encode_ouch` = `std::visit` over `ResponseItem::msg` (an `std::variant<Accept,Fill,Cancel,Reject>`)
calling the matching `ouch_codec` encoder for each. **Note:** `Accept`/`Fill`/`Cancel`/`Reject`
are now host-order *semantic* structs (not raw OUCH wire structs) — you encode them to the
wire here. (Talk to us if you want a helper that maps semantic → wire structs.)

### Group 3 — ConnRegistry (`conn_id → socket`)
```cpp
class ConnRegistry {
    std::mutex m_;                                    // mutates only on connect/disconnect
    std::unordered_map<hft::ConnId, SocketHandle> map_;
public:
    void add(hft::ConnId id, SocketHandle s){ std::lock_guard l(m_); map_[id]=s; }
    bool get(hft::ConnId id, SocketHandle& out){ std::lock_guard l(m_);
        auto it=map_.find(id); if(it==map_.end()) return false; out=it->second; return true; }
    void remove(hft::ConnId id){ std::lock_guard l(m_); map_.erase(id); }
};
```

---

## 3. Group 4 — ITCH egress (re-home the feed translation)

Today the ITCH translation lives in `main.cpp`'s synchronous `PublishingEngine`. In the new
model it must move to the **async worker→publisher path**:

- Add an **ITCH ring** type (SPSC, one per worker) — element = your ITCH event(s) + the
  `seq` (for optional global feed ordering).
- The **worker** emits ITCH events from each `MatchResult` and pushes them to its ITCH ring.
  **Dedup rule:** one ITCH `OrderExecuted` *per trade* — emit only on the **Maker** leg
  (`fill.role == LiquidityRole::Maker`; exactly one per trade), using the maker's
  `order_reference_number` as the ITCH ref. (OUCH still emits both legs; ITCH is one.)
- The **publisher** drains the K ITCH rings, stamps the monotonic feed seqno, sends UDP.

The translation logic itself (AddOrder / OrderExecuted / Cancel field mapping) already
exists in `main.cpp`'s `PublishingEngine` — lift it into the worker/publisher path. We can
help split it; the per-trade dedup is the only behavioral change.

> Heads-up: a stale `encode_replace_order` referencing the removed `ReplaceOrderMessage`
> was deleted from `common/.../ouch_codec.hpp` (replace is no longer in the interface).

---

## 4. What's ALREADY DONE (don't rebuild)

| Piece | Where | Status |
|---|---|---|
| `IMatchingEngine` + `Accept/Fill/Cancel/Reject` (+ `conn_id` on `Fill`) | `common/.../interfaces/matching_engine.hpp` | ✅ |
| `ConnId`, `SeqNo` | `common/.../types.hpp` | ✅ |
| `WorkItem`, `ResponseItem`, ring aliases | `common/.../exchange_queue.hpp` | ✅ |
| `partition_of`, `build_engines`, `sequencer_loop`, `worker_loop` | `exchange/sequencer/Sequencer.hpp` | ✅ (compiles) |
| MatchingEngine (single-threaded, lock-free, maker+taker fills, seq-derived IDs) | `exchange/matching/` | ✅ 9 tests, TSan/ASan clean |
| `main()` wiring blueprint | `exchange/main.cpp` (commented block) | ✅ ready to uncomment |

**Contracts you code against** (already defined, in `common/.../exchange_queue.hpp`):
```cpp
struct WorkItem    { ConnId conn_id; SeqNo seq; char kind; char route_stock[8]; union{EnterOrderMessage enter; CancelOrderMessage cancel;}; };
struct ResponseItem{ ConnId conn_id; std::variant<Accept,Fill,Cancel,Reject> msg; };
using IngressRing  = SpscRingBuffer<WorkItem, 1024>;
using PartitionRing= SpscRingBuffer<WorkItem, 1024>;
using OuchRing     = SpscRingBuffer<ResponseItem, 4096>;
```

---

## 5. Final node wiring (after G3/G4 land — node/Group 2 can do this)

Uncomment the blueprint in `main.cpp`:
```cpp
auto engines = exchange::sequencer::build_engines(symbols);   // K independent engines
static std::array<hft::IngressRing, 64> ingress;              // [conn_id]
std::array<hft::PartitionRing, K> partition;
std::array<hft::OuchRing, K>      ouch;
std::atomic<bool> running{true};
std::thread seq_t(sequencer_loop, ingress.data(), n_conn, std::ref(partition), std::ref(running));
for (p in 0..K) workers.emplace_back(worker_loop, std::ref(*engines[p]),
                                     std::ref(partition[p]), std::ref(ouch[p]), std::ref(running));
// OEG accept loop → connection_loop(id, sock, ingress[id], reg)
// exit_loop(ouch, reg, running)
// publisher drains itch[*]
```

---

## 6. Decisions to agree (cross-group, before coding)

1. **`maxConns`** (ingress array size, power of two) and **K** (workers ≈ cores).
2. **Cancel routing:** G3 supplies `route_stock` for cancels — confirm the source (token→symbol map on the gateway).
3. **Backpressure:** order-entry ring full → spin (don't drop); ITCH full → drop+log ok.
4. **Semantic→wire encoding for OUCH:** who owns `encode_ouch` (G3) and do you want a helper from us mapping `Accept/Fill/Cancel/Reject` → OUCH wire structs?
5. **ConnRegistry / Exit Gateway ownership** — both G3.
6. **`seq` on ITCH events** — needed only if you want a globally seq-ordered feed; per-symbol order is already guaranteed.

---

## 7. The one-line ask
**First: fix the two OEG call sites so the tree builds again** (it's red for everyone right
now). Then: OEG→ingress producer, new Exit Gateway + ConnRegistry (G3), ITCH egress
re-home (G4). Everything you build against is already defined in
`common/.../exchange_queue.hpp` and `exchange/sequencer/Sequencer.hpp`.
