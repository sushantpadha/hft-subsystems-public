# Plan: MPSC ingress + SPSC egress (single-sequencer matching)

Move from "thread-per-connection + per-instrument locks" to a **single matching
thread fed by one queue** — the real-exchange sequencer model (LMAX-style).

## What determinism this actually buys (and what it doesn't)

- **Buys:** one FIFO ingress queue → a single total order → single-threaded matching
  → output is **fully replayable** given the input sequence. That's the real win.
- **Does NOT buy:** ordering vs wire-send time. The *enqueue* is still a race between
  connection threads (whoever pushes first wins) — same race the lock had. Once
  sequenced, it's deterministic; before sequencing, it isn't. (Same conclusion as the
  earlier analysis — the queue moves the race, it doesn't remove it. The value is a
  single replayable sequence + a simpler engine, not "correct" cross-connection order.)

## Topology

```
N conn threads        ┌─────────────┐      1 matching        ┌────────────┐     1 exit
(OEG, READ-ONLY) ─push→│ INGRESS MPSC │─pop→  thread     ─push→│ EGRESS SPSC │─pop→ gateway ─write→ sockets
                       └─────────────┘   (the sequencer)       └────────────┘
```

- **Ingress = MPSC** — N producers (connection threads), 1 consumer (matching thread).
- **Egress = SPSC** — **1 producer** (the single matching thread), 1 consumer (exit
  gateway). One matching thread ⇒ one producer ⇒ SPSC. Use `common`'s `SpscRingBuffer`.
  (You said "MPSC for responses" — it's SPSC here, because all responses come from the
  one matching thread. It'd only be MPSC if matching stayed multi-threaded, which kills
  the determinism that motivated this.)

## The big consequence: the matching engine gets SIMPLER

A single consumer means **no concurrent access to the books**, so you **remove** the
concurrency machinery you just added:
- delete `book_locks_` (`PaddedMutex` vector) and `token_mtx_`,
- revert `next_order_ref_`/`next_match_id_` from `std::atomic` back to plain `uint64_t`,
- `process_order` / `process_cancel_order` keep the same signatures — they're just
  called only by the matching thread now.

The engine returns to single-threaded; determinism comes from the *queue*, not locks.

## Components & changes

### 1. Queue item types (new — `common/` or `exchange/`)
```cpp
struct WorkItem {                 // ingress
    uint32_t conn_id;
    enum class Kind { Enter, Cancel } kind;
    union { EnterOrderMessage enter; CancelOrderMessage cancel; };  // or std::variant
};
struct ResponseItem {             // egress
    uint32_t conn_id;             // which client socket to write to
    std::variant<Accept, Fill, Cancel, Reject> msg;
};
```

### 2. Ingress MPSC queue — pick an implementation
- **(a) mutex + `std::deque`** — simplest, correct, fine at ~8 producers. **Start here.**
- (b) lock-free MPSC (Vyukov) — add to `common/`; optimize later if it shows up in p99.
- (c) N × `SpscRingBuffer` (one per connection) drained round-robin — lock-free, reuses
  `common`, but the total order is then the drain policy, not a single FIFO.

Recommend (a), measure, escalate to (b)/(c) only if the queue is a bottleneck.

### 3. Egress SPSC queue
`SpscRingBuffer<ResponseItem, K>` from `common/`. Single producer / single consumer — no
new queue type needed.

### 4. OrderEntryGateway (Group 3) → ingress-only
Per-connection thread: `read_exact` message, tag with `conn_id`, push `WorkItem` to the
ingress queue. **No matching call, no socket writes.**

### 5. Matching thread (new — exchange node)
```
loop:
  WorkItem w = ingress.pop();
  MatchResult r;
  if (w.kind == Enter)  engine.process_order(w.enter, w.conn_id, r);
  else                  engine.process_cancel_order(w.cancel, w.conn_id, r);
  for each response in r (accepted / executions / cancelled / rejected):
      egress.push(ResponseItem{ conn_id_for_that_response, msg });
```

### 6. Exit Gateway (new — Group 3)
Single thread: `egress.pop()` → look up socket by `conn_id` (shared `conn_id → SocketHandle`
registry) → encode → `write_all`. **The only writer to client sockets.**

### 7. Connection-id correlation (the real work)
- Every order carries `conn_id` from ingress.
- **Aggressor** responses: matching thread tags them with the `WorkItem.conn_id`. Easy.
- **Resting-order fills:** when an incoming order hits a resting order, the resting
  *owner* (a different connection) must also get a Fill. So:
  - store `conn_id` with each resting order — extend `token_to_id_`'s value, AND keep an
    `OrderId → conn_id` map (matching finds the resting order by `OrderId` via
    `front_order_id`),
  - on each fill, emit **two** Fills: aggressor (current `conn_id`) and resting (looked-up
    `conn_id`). This is the maker `'A'` leg you deferred earlier — the Exit Gateway is
    exactly what makes it deliverable.

### 8. Interface (`common/`, freeze with Groups 3/4)
- Add `conn_id` to `process_order` / `process_cancel_order` so the engine can tag the
  `Accept` and store it on resting orders: `process_order(order, conn_id, MatchResult&)`.
- Decide whether `Fill`/`Accept`/`Cancel` carry `conn_id`, or the matching thread attaches
  it when building `ResponseItem`. (Cleanest: matching thread attaches it, except the
  resting-fill leg which the engine must surface with the resting owner's `conn_id`.)

## Who owns what
- **Yours (Group 2, graded):** strip the locks/atomics/`token_mtx_`; add `conn_id`
  threading + `OrderId→conn_id` map; emit both-leg fills.
- **Group 3 (graded):** ingress/egress wiring in the gateway, the matching-thread loop,
  Exit Gateway, `conn_id → socket` registry.
- **`common/` (freeze together):** `WorkItem`/`ResponseItem`, queue types, the `conn_id`
  interface additions.

## Migration order
1. Define `WorkItem`/`ResponseItem` + the two queues (mutex-MPSC ingress, `SpscRingBuffer`
   egress).
2. Add `conn_id` to the interface + engine (tag `Accept`, store on resting orders,
   `OrderId→conn_id`).
3. **Strip locks/atomics/`token_mtx_`** from the engine (single-threaded now). Re-run the
   8 tests — all should still pass (the concurrency test becomes redundant; keep it or
   repoint it at the queue).
4. OEG: push to ingress instead of calling the engine.
5. Matching thread: drain ingress → engine → egress.
6. Exit Gateway: drain egress → sockets.
7. Tests: a queue round-trip test, and a **determinism/replay test** (same input sequence
   in → byte-identical output) — that's the property this whole change exists to provide.

## Open decisions
- Ingress queue impl: mutex / lock-free / N-SPSC.
- **Backpressure:** bounded queue full → block the producer, or drop + log? (Real
  exchanges size generously and drop+log rather than block in the hot path.)
- `conn_id` lifecycle: how a disconnect is handled on both ingress and exit sides.
- Does `Fill` carry `conn_id`, or does the matching thread attach it?
