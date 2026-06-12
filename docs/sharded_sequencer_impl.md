# At-Scale Architecture — Sequencer + Sharded Parallel Matching

**Design to present:** one serial **sequencer** stamps a global order; matching runs in
**parallel, sharded by symbol**; output is **deterministically replayable** per symbol.
This is the NASDAQ/LMAX shape: serialize the *ordering decision* at one cheap point, then
parallelize the *expensive* matching where symbols don't interact.

```
N conn threads        ┌───────────┐  global SeqNo   ┌──────────────┐
(read sockets) ─push→  │ SEQUENCER  │ stamps + routes │ K worker queues│
   per-conn            │ (1 thread) │ by symbol→shard │  (SPSC each)   │
   SPSC rings          └───────────┘                 └──────┬─────────┘
                                                            │ pop in SeqNo order
                                              ┌─────────────┴─────────────┐
                                              │  K MATCHING WORKERS         │ (parallel)
                                              │  each: own MatchingEngine,  │
                                              │  own partition's symbols,   │
                                              │  NO shared mutable state    │
                                              └──────┬───────────────┬──────┘
                                       OUCH SPSC×K  │               │  ITCH SPSC×K
                                                    ▼               ▼
                                              Exit Gateway      MD Publisher
                                              (1 consumer)      (1 consumer)
```

## Why this is parallel AND deterministic
- **Sequencer** = single serial point → assigns a global `SeqNo` to every order. Cheap
  (a counter). This is the canonical order, fixed once, here.
- **Sharding** is safe because **matching has no cross-symbol dependencies** — AAPL's book
  never reads GOOG's. So worker A (AAPL) and worker B (GOOG) run in parallel with zero
  interaction.
- **Determinism / replay:** each symbol lives in exactly one partition, processed in
  `SeqNo` order → its output depends only on its own ordered subsequence → replay the
  per-partition log, get identical results. Cross-symbol interleaving on the wire varies,
  but no symbol's outcome does (that's the property that matters).
- **Lock-free:** each worker fully owns its partition's books + state. No shared mutable
  data between workers ⇒ no locks. IDs are derived from `SeqNo` (below) so even the
  counters aren't shared.

## Queue inventory (all `SpscRingBuffer` — no MPSC needed)
| Stage | Count | Producer→Consumer |
|---|---|---|
| ingress | N (one per conn) | conn thread → sequencer |
| dispatch | K (one per worker) | sequencer → worker |
| OUCH egress | K (one per worker) | worker → exit gateway (drains round-robin) |
| ITCH egress | K (one per worker) | worker → publisher (drains round-robin) |

Total `N + 3K`. Every ring stays single-producer/single-consumer, so `SpscRingBuffer`
works everywhere — the only serial choke is the sequencer, which is intentional.

---

## REVISED Section 0 — `common/` interfaces

On top of what you already landed (`ConnId`, `Fill.conn_id`, `process_*` takes `ConnId`):

### 0.1 — add a global sequence type
`common/include/hft/types.hpp`:
```cpp
using SeqNo = uint64_t;     // global order stamp, assigned by the sequencer
```

### 0.2 — pass `SeqNo` into the engine entry points
The engine derives globally-unique, deterministic IDs from `seq` (see §1.3), so it needs it:
```cpp
virtual void process_order(const protocol::ouch42::EnterOrderMessage& order,
                           ConnId conn_id, SeqNo seq, MatchResult& out_result) = 0;
virtual void process_cancel_order(const protocol::ouch42::CancelOrderMessage& order,
                                  ConnId conn_id, SeqNo seq, MatchResult& out_result) = 0;
```
(`Fill.conn_id` from before stays; optionally add `SeqNo seq` to `Fill`/`Accept` if the
ITCH side wants to order the feed by input seq — recommended, see §5.)

**Ripple:** engine impl, `main.cpp` adapter, tests — all gain the `seq` arg.

---

## REVISED Section 1 — engine header (`MatchingEngine.hpp`)

The engine is **still a single-threaded object** — but now you instantiate **K of them**,
one per worker, each constructed with only its partition's symbols. So the header changes
are *almost* the single-thread plan, with one key difference: **IDs come from `SeqNo`, not
from per-engine counters** (per-engine counters wouldn't be globally unique across K workers).

### 1.1 — remove concurrency headers/members (same as single-thread plan)
- delete `#include <atomic>`, `#include <mutex>`
- delete `PaddedMutex`, `book_locks_`, `token_mtx_`

### 1.2 — REMOVE the id counters (this is the at-scale difference)
```cpp
// DELETE:
//   std::atomic<uint64_t> next_match_id_{...};
//   std::atomic<uint64_t> next_order_ref_{...};
```
They're replaced by `SeqNo`-derived IDs in the `.cpp` (§ below). No shared counters ⇒
workers stay independent ⇒ lock-free + deterministic.

### 1.3 — reverse map for maker fills (Decision 1, same as before)
```cpp
struct OrderRef{ hft::OrderId id; std::size_t book_idx; hft::Side side; };
std::unordered_map<std::string, OrderRef> token_to_id_;

struct Owner { hft::ConnId conn; hft::OrderToken token; };
std::unordered_map<hft::OrderId, Owner> id_to_owner_;        // OrderId -> {conn, token}
```

### 1.4 — `do_enter` signature: add `book_idx`, `conn_id`, `seq`
```cpp
bool do_enter(hft::Side S, hft::OrderId ref, hft::Price P, hft::Quantity Q,
              const char* token, std::size_t book_idx,
              hft::ConnId conn_id, hft::SeqNo seq,
              hft::OrderBook<N>& book, MatchResult& out_result);
```

### 1.5 — (unchanged) `process_*` overrides already match the new interface once you add
`SeqNo seq` to them.

---

## Section 2-4 — engine `.cpp` (same shape as single-thread, with SeqNo IDs)

- **De-lock** `process_order`/`process_cancel_order` (no lock guards — each engine is
  single-threaded within its worker).
- **Derive IDs from `seq`** (globally unique, deterministic, no shared state):
  ```cpp
  hft::OrderId ref = seq;                          // order_reference_number = its SeqNo
  uint64_t match_id = (seq << 20) | fill_index;    // unique per fill, deterministic
  ```
  (Pick a `fill_index` bound — ≤ ~1M fills/order is plenty for `<< 20`.)
- **Maker-leg fills** + `id_to_owner_` bookkeeping — exactly as in the single-thread plan
  (§4 of `matching_engine_sequencer_impl.md`): emit taker (conn=submitter) + maker
  (conn=resting owner, looked up in `id_to_owner_`), same `match_id`.
- On rest: `token_to_id_[tok]={ref,book_idx,side}; id_to_owner_[ref]={conn_id, tok};`
- On full fill / cancel: erase both maps for that `OrderId`.

---

## Section 5 — Sequencer + sharding + workers (node / Group 3)

### 5.1 Partition map
```cpp
inline std::size_t partition_of(const char* stock8, std::size_t K) {
    return (mix(symbol_int(stock8))) % K;       // reuse the engine's mixer
}
```
Each symbol → exactly one partition → one worker → one `MatchingEngine` instance.

### 5.2 Sequencer thread (the serial choke)
```
loop:
  drain ingress rings round-robin → for each WorkItem w:
     w.seq = next_seq_++;                        // global order assigned HERE, once
     p = partition_of(w.enter.stock / w.cancel..., K);
     worker_q[p].try_push(w);                    // SPSC: sequencer is the only producer
```

### 5.3 Worker thread (one per partition, parallel)
```
loop:
  if (!worker_q[id].try_pop(w)) continue;
  MatchResult r;
  if (w.kind=='O') engine_[id].process_order (w.enter,  w.conn_id, w.seq, r);
  else             engine_[id].process_cancel_order(w.cancel, w.conn_id, w.seq, r);
  // OUCH out (this worker's SPSC ring → exit gateway):
  if (r.accepted)  ouch_out[id].push({w.conn_id, *r.accepted});
  for (auto& f : r.executions) ouch_out[id].push({f.conn_id, f});
  if (r.cancelled) ouch_out[id].push({w.conn_id, *r.cancelled});
  if (r.rejected)  ouch_out[id].push({w.conn_id, *r.rejected});
  // ITCH out (this worker's SPSC ring → publisher), one event per trade, carry seq:
  ...
```
Each worker owns `engine_[id]` (built with partition `id`'s symbols) → no shared state.

### 5.4 Exit Gateway / Publisher
Single consumer each, drains the K OUCH / K ITCH rings round-robin, routes by `conn_id`
(OUCH) / stamps feed seqno (ITCH).

---

## Section 6 — Globally-unique-ID + feed-ordering notes
- `order_reference_number = seq` ⇒ unique across all workers for free.
- `match_id` derived from `seq` ⇒ unique + deterministic, no shared counter.
- **Feed determinism:** if you want the ITCH feed ordered by input sequence, carry `seq`
  on each ITCH event and have the publisher order/stamp by it. Per-symbol order is already
  guaranteed (one partition). Cross-symbol feed interleaving by `seq` is optional polish.

---

## Section 7 — Tests
- **Engine (unchanged-ish):** the 8 existing tests run against a single `MatchingEngine`
  instance (a 1-partition degenerate case) — pass `seq` and `conn_id`. Maker-leg + cancel
  tests as planned.
- **Sharded determinism:** feed a fixed scripted multi-symbol sequence through the
  sequencer twice → identical per-partition `MatchResult` streams.
- **Parallel no-race:** K workers under load → ASan/TSan clean (trivially, since no shared
  state — that's the point to *demonstrate* to the engineer).

---

## Section index
0. common/: `SeqNo` + `seq` param   ← do next
1. engine header: de-lock, drop counters (SeqNo IDs), maps, `do_enter` sig
2-4. engine .cpp: de-lock, SeqNo IDs, maker fills
5. sequencer + partition router + K workers (node/G3)
6. ID uniqueness + feed ordering
7. tests

## Decisions to lock
- **K** (worker/partition count) — match core count (e.g. 8).
- **`match_id` encoding** — `(seq<<20)|idx` or a (seq, idx) pair; pick the bit split.
- **Feed ordering** — per-symbol only (simple) vs global-by-seq (polish)?
- **K MatchingEngine instances** confirmed (vs one shared) — independent state is what buys
  lock-free + the clean determinism story.
