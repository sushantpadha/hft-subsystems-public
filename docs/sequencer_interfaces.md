# Sequencer Migration — Every Interface That Changes (with snippets)

Ingress uses `hft::SpscRingBuffer` (single-producer) → therefore **one ring per
connection thread**, drained by the single matching thread. Egress is one ring
(single matching-thread producer → single exit-gateway consumer).

```
conn thread 0 ─push→ ring[0] ┐
conn thread 1 ─push→ ring[1] ┤  matching      ┌ egress ring ┐   exit
      ...                    ├─ thread  ─push→ │ (SPSC)      │─→ gateway → sockets
conn thread k ─push→ ring[k] ┘  (drains all)   └─────────────┘
```

Within a connection: strict FIFO. Across connections: round-robin merge by the
matching thread's drain order (deterministic given that drain policy; the cross-
connection race still exists, same as before — see `sequencer_mpsc_plan.md`).

---

## A. New types (`common/` — freeze with Groups 3/4)

### A1. `WorkItem` — ingress ring element
Carries the inbound OUCH message + the connection it came from. `EnterOrderMessage`
and `CancelOrderMessage` are PODs, so a union is trivially copyable (ring-safe).

```cpp
// common/include/hft/exchange_queue.hpp  (new header)
#pragma once
#include "hft/ouch_42.hpp"
#include "hft/spsc_ring_buffer.hpp"

namespace hft {

using ConnId = uint32_t;

struct WorkItem {
    ConnId conn_id{};
    char   kind{};                       // 'O' = enter, 'X' = cancel
    union {
        protocol::ouch42::EnterOrderMessage  enter;
        protocol::ouch42::CancelOrderMessage cancel;
    };
    WorkItem() : conn_id(0), kind(0), enter{} {}   // union needs an explicit ctor
};
```

### A2. `ResponseItem` — egress ring element
One outbound response, tagged with the destination connection.

```cpp
#include <variant>
#include "hft/interfaces/matching_engine.hpp"   // Accept/Fill/Cancel/Reject

namespace hft {

struct ResponseItem {
    ConnId conn_id{};                                  // which socket to write to
    std::variant<Accept, Fill, Cancel, Reject> msg{};  // all are trivially copyable
};

}  // namespace hft
```

### A3. Ring type aliases
```cpp
inline constexpr std::size_t kIngressDepth = 1024;   // power of two
inline constexpr std::size_t kEgressDepth  = 4096;   // power of two
using IngressRing = SpscRingBuffer<WorkItem,     kIngressDepth>;
using EgressRing  = SpscRingBuffer<ResponseItem, kEgressDepth>;
```

---

## B. Ring storage (gateway/node — Group 3)

`SpscRingBuffer` holds atomics → **non-movable, non-copyable** → it cannot go in a
`std::vector` (which may reallocate/move). Use a fixed array or heap-pin each:

```cpp
inline constexpr std::size_t kMaxConns = 64;            // power of two upper bound
std::array<hft::IngressRing, kMaxConns> ingress_;        // one per conn slot
hft::EgressRing egress_;                                  // single egress ring
```
`conn_id` doubles as the index into `ingress_` (0..kMaxConns-1).

---

## C. `MatchResult` struct change (`common/`)

### C1. Add `conn_id` to `Fill` — REQUIRED for resting-leg routing
A single match produces **two** fills going to **two different connections** (aggressor
+ resting owner). So each `Fill` must carry its own destination:

```cpp
struct Fill {
    hft::OrderToken   user_order_token;
    hft::OrderId      order_reference_number;
    uint16_t          stock_locate;
    hft::Quantity     shares;
    hft::Price        price;
    hft::LiquidityRole role;
    uint64_t          match_id;
    bool              at_display_price;
    hft::Timestamp    timestamp;
    hft::ConnId       conn_id;            // ← ADD: who this fill is reported to
};
```
`Accept`/`Cancel`/`Reject` do **not** need `conn_id` — they always go to the submitter,
so the matching thread tags those from `WorkItem.conn_id`. Only `Fill` can diverge.

---

## D. `IMatchingEngine` signature change (`common/`)

### D1. Thread `conn_id` into the entry points
The engine needs `conn_id` to (a) stamp the aggressor's fills and (b) store it on resting
orders so a *future* fill can be routed to the resting owner.

```cpp
class IMatchingEngine {
public:
    virtual ~IMatchingEngine() = default;

    virtual void process_order(
        const protocol::ouch42::EnterOrderMessage& order,
        ConnId conn_id,                                   // ← ADD
        MatchResult& out_result) = 0;

    virtual void process_cancel_order(
        const protocol::ouch42::CancelOrderMessage& order,
        ConnId conn_id,                                   // ← ADD
        MatchResult& out_result) = 0;
};
```

**Ripple — every implementer + caller of this signature must update:**
- `exchange/matching/MatchingEngine.{hpp,cpp}` (real impl) — yours.
- `exchange/main.cpp` `PublishingEngine` adapter — node plumbing.
- `tests/unit/test_matching_engine.cpp` — pass a dummy `conn_id` (e.g. `0`).
- any other `IMatchingEngine` subclass.

---

## E. `MatchingEngine` internals (yours — graded)

### E1. Drop the concurrency machinery (single matching thread now)
```cpp
// REMOVE:
//   struct alignas(64) PaddedMutex { std::mutex m; };
//   std::vector<PaddedMutex> book_locks_{...};
//   std::mutex token_mtx_;
// REVERT:
uint64_t next_match_id_{1000000};      // was std::atomic
uint64_t next_order_ref_{500000};      // was std::atomic
```

### E2. Store `conn_id` on resting orders + an `OrderId → conn_id` map
```cpp
struct OrderRef { hft::OrderId id; std::size_t book_idx; hft::Side side; hft::ConnId conn_id; };
std::unordered_map<std::string, OrderRef> token_to_id_;       // token  -> ref (+conn)
std::unordered_map<hft::OrderId, hft::ConnId> id_to_conn_;    // OrderId-> conn (resting-fill lookup)
```
On rest: `id_to_conn_[ref] = conn_id;`  On full fill / cancel: `id_to_conn_.erase(id);`

### E3. Emit BOTH legs of every fill, each with its `conn_id`
In the match loop, before `execute_order`, you already know the resting `OrderId` from
`front_order_id`. Look up its conn and push a second `Fill`:
```cpp
hft::OrderId resting_id = book.front_order_id(opp);
hft::ConnId  resting_conn = id_to_conn_.count(resting_id) ? id_to_conn_[resting_id] : 0;
hft::ExecutionFill f = book.execute_order(resting_id, qty_left);

Fill aggr{};  /* ... */ aggr.role = hft::LiquidityRole::Taker;  aggr.conn_id = conn_id;
Fill rest{};  /* ... */ rest.role = hft::LiquidityRole::Maker;  rest.conn_id = resting_conn;
out_result.executions.push_back(aggr);
out_result.executions.push_back(rest);
if (/* resting fully filled */) id_to_conn_.erase(resting_id);
```
The `Accept` is stamped with the submitter `conn_id` (passed in). `do_enter` gains a
`ConnId conn_id` param.

---

## F. `conn_id → socket` registry (gateway — Group 3)

Both gateways share it: Entry registers on accept, Exit looks up on write, either side
removes on disconnect.

```cpp
class ConnRegistry {
public:
    void   add(hft::ConnId id, SocketHandle s);   // entry GW, on accept
    SocketHandle* get(hft::ConnId id);            // exit GW, on each response (nullptr if gone)
    void   remove(hft::ConnId id);                // on disconnect
private:
    std::mutex mtx_;                              // registry mutates rarely; mutex is fine
    std::unordered_map<hft::ConnId, SocketHandle> map_;
};
```

---

## G. Order Entry Gateway — producer side (Group 3)

Per-connection thread is now **read-only + push**:
```cpp
void connection_loop(hft::ConnId conn_id, SocketHandle sock,
                     hft::IngressRing& my_ring, ConnRegistry& reg) {
    reg.add(conn_id, sock);
    for (;;) {
        char type;
        if (!read_exact(sock, &type, 1)) break;              // disconnect
        hft::WorkItem w; w.conn_id = conn_id; w.kind = type;
        if (type == 'O')      read_exact(sock, &w.enter,  sizeof(w.enter));
        else if (type == 'X') read_exact(sock, &w.cancel, sizeof(w.cancel));
        else continue;
        while (!my_ring.try_push(w)) { /* backpressure: spin / drop+log */ }
    }
    reg.remove(conn_id);
}
```

---

## H. Matching thread — the sequencer (node — Group 3 / shared)

Drains all ingress rings round-robin, runs the engine, fans responses to egress:
```cpp
void matching_loop(std::array<hft::IngressRing, kMaxConns>& ingress,
                   std::size_t n_conns, hft::EgressRing& egress,
                   hft::IMatchingEngine& engine) {
    hft::WorkItem w;
    for (;;) {
        for (std::size_t c = 0; c < n_conns; ++c) {
            if (!ingress[c].try_pop(w)) continue;
            MatchResult r;
            if (w.kind == 'O') engine.process_order(w.enter,  w.conn_id, r);
            else               engine.process_cancel_order(w.cancel, w.conn_id, r);

            if (r.accepted)  push_resp(egress, {w.conn_id, *r.accepted});
            for (auto& f : r.executions) push_resp(egress, {f.conn_id, f});   // per-fill conn
            if (r.cancelled) push_resp(egress, {w.conn_id, *r.cancelled});
            if (r.rejected)  push_resp(egress, {w.conn_id, *r.rejected});
        }
    }
}
```
(`push_resp` = `while(!egress.try_push(item)){...}`.)

---

## I. Order Exit Gateway — consumer side (Group 3)

```cpp
void exit_loop(hft::EgressRing& egress, ConnRegistry& reg) {
    hft::ResponseItem item;
    std::array<std::byte, 256> buf;
    for (;;) {
        if (!egress.try_pop(item)) continue;
        SocketHandle* s = reg.get(item.conn_id);
        if (!s) continue;                              // client gone
        std::size_t n = encode_response(item.msg, buf); // OUCH-encode the variant
        write_all(*s, buf.data(), n);
    }
}
```

---

## J. Full ripple checklist (what each change touches)

| Interface change | Files that must update |
|---|---|
| `WorkItem` / `ResponseItem` / ring aliases (A) | new `common/.../exchange_queue.hpp` |
| `Fill.conn_id` (C1) | `common/.../interfaces/matching_engine.hpp`; engine `do_enter` (set it); exit-gateway routing (reads it); any test asserting `Fill` fields |
| `process_*` gains `ConnId` (D1) | `interfaces/matching_engine.hpp`; `MatchingEngine.{hpp,cpp}`; `main.cpp` `PublishingEngine`; `test_matching_engine.cpp` |
| engine internals (E) | `MatchingEngine.{hpp,cpp}` only (yours) |
| `ConnRegistry` (F) | new gateway header; both gateways |
| ingress producer (G) | `OrderEntryGateway.{hpp,cpp}` |
| matching thread (H) | `main.cpp` (or a new `Sequencer` component) |
| exit gateway (I) | new `OrderExitGateway.{hpp,cpp}` + `main.cpp` wiring |

## K. Decisions to lock before coding
- **Backpressure** on a full ring: spin, block, or drop+log? (Pick drop+log for the feed,
  spin for order entry, or size rings generously.)
- **`kMaxConns` / depths** — powers of two; size to the connection count.
- **Drain fairness** — strict round-robin is fine at ~8 conns; note it defines the cross-
  connection order.
- **Maker-leg fills** — confirm Group 4 (publisher) and the firm want both legs now, or
  gate the maker leg behind a flag until the Exit Gateway is ready.
