# Sequencer Migration — Changes Report

Single-sequencer model: N connection threads → per-connection ingress rings → one
matching thread → egress ring → one Exit Gateway → sockets. Decouples the OEG (pure
ingress, never waits) and makes matching single-threaded + replayable.

Detail: `sequencer_mpsc_plan.md` (architecture) and `sequencer_interfaces.md` (snippets).

---

## 1. Summary of changes by area

| # | Change | File(s) | Owner | Status |
|---|---|---|---|---|
| 1 | `WorkItem`, `ResponseItem`, `ConnId`, ring aliases | new `common/include/hft/exchange_queue.hpp` | common (freeze G3/G4) | ☐ |
| 2 | `Fill` gains `conn_id` | `common/.../interfaces/matching_engine.hpp` | common (freeze) | ☐ |
| 3 | `process_order`/`process_cancel_order` gain `ConnId` param | `common/.../interfaces/matching_engine.hpp` | common (freeze) | ☐ |
| 4 | Engine: drop locks/`token_mtx_`, revert atomics → plain `uint64_t` | `MatchingEngine.{hpp,cpp}` | **G2 (you)** | ☐ |
| 5 | Engine: `OrderId→conn_id` map, `conn_id` on resting orders, both-leg fills | `MatchingEngine.{hpp,cpp}` | **G2 (you)** | ☐ |
| 6 | `ConnRegistry` (`conn_id → SocketHandle`) | new gateway header | G3 | ☐ |
| 7 | OEG → ingress producer (read + push, no replies) | `OrderEntryGateway.{hpp,cpp}` | G3 | ☐ |
| 8 | Matching thread (sequencer loop) | `main.cpp` or new `Sequencer` | G3 / shared | ☐ |
| 9 | Order Exit Gateway (egress consumer) | new `OrderExitGateway.{hpp,cpp}` + `main.cpp` | G3 | ☐ |
| 10 | `PublishingEngine` adapter: new `process_*` signature | `exchange/main.cpp` | node plumbing | ☐ |
| 11 | Tests: pass `conn_id`; queue round-trip; replay determinism | `tests/unit/test_matching_engine.cpp` (+ new) | G2 / AI-allowed | ☐ |

---

## 2. What gets REMOVED (net simplification)

Single matching thread ⇒ no concurrent book access ⇒ delete the machinery added for the
locked model:
- `struct PaddedMutex` + `std::vector<PaddedMutex> book_locks_`
- `std::mutex token_mtx_` and all its lock guards in `process_order`/`process_cancel_order`
- `std::atomic` on `next_match_id_` / `next_order_ref_` → plain `uint64_t`
- the deadlock-avoidance lock dance (lookup→release→book→release) collapses back to
  straight-line code, since nothing is contended.

`process_order` / `process_cancel_order` keep their bodies (matching unchanged); they just
gain a `conn_id` param and lose the lock blocks.

---

## 3. What gets ADDED

- **Connection identity** threaded end-to-end: `WorkItem.conn_id` → engine → `Fill.conn_id`
  / `Accept` → `ResponseItem.conn_id` → socket lookup.
- **Two lock-free rings**: `SpscRingBuffer<WorkItem>` per connection (ingress),
  `SpscRingBuffer<ResponseItem>` single (egress).
- **Maker-leg fills**: every match now emits the resting side's fill too, routed to the
  resting owner's `conn_id` — the `'A'`/Maker report that was deferred is now deliverable
  via the Exit Gateway.
- **Two new threads of control**: the matching/sequencer thread and the Exit Gateway thread.

---

## 4. Data-flow contract (the seam)

```
OEG thread:      read order → WorkItem{order, conn_id} → ingress_ring[conn_id].try_push()  → loop (never waits)
matching thread: try_pop(WorkItem) → process_*(msg, conn_id, result)
                 → for each msg in result: egress.try_push(ResponseItem{conn_id, msg})
exit thread:     try_pop(ResponseItem) → ConnRegistry.get(conn_id) → encode → write_all
```
`MatchResult` stays a transient per-call buffer on the matching thread; it is **decomposed**
into per-message `ResponseItem`s (each independently routable), because one match can
target multiple connections (aggressor + resting owner).

---

## 5. Risks / decisions to lock before coding

- **Backpressure**: ring full → spin / block / drop+log. (Order entry: don't silently drop;
  feed: drop+log is acceptable.)
- **Rings are non-movable** (atomics) → store in `std::array`, never `std::vector`.
- **`conn_id` lifecycle**: disconnect must `ConnRegistry.remove`; exit thread tolerates a
  missing socket (`get` → nullptr → skip).
- **Drain fairness**: round-robin across ingress rings defines cross-connection order;
  fine at ~8 conns, document it.
- **Cross-group freeze**: items 1–3 are `common/` interface changes — agree with Groups 3/4
  before anyone codes against them (README §7).

---

## 6. Migration order (smallest safe steps)

1. Land `common/` types + interface changes (items 1–3); update `test_matching_engine.cpp`
   to pass `conn_id=0` so it still builds/passes.
2. Engine: add `conn_id` plumbing + both-leg fills (item 5), keeping behavior; re-run the
   8 tests.
3. Engine: strip locks/atomics (item 4) — single-threaded again; re-run tests + ASan/TSan
   (TSan now trivially clean; ASan still valuable).
4. Gateway: `ConnRegistry`, ingress producer, sequencer loop, Exit Gateway (items 6–9).
5. `main.cpp` wiring + adapter (items 8, 10).
6. Add queue round-trip + **replay-determinism** test (item 11) — the property this whole
   migration exists to deliver.

---

## 7. Net effect

- OEG no longer blocks on matching — pure ingress handoff.
- Matching is single-threaded and deterministic/replayable given the input sequence.
- Resting-order fills become deliverable (Exit Gateway + per-fill `conn_id`).
- The matching engine gets **smaller** (locks removed), not bigger.
- Tradeoff: loses cross-instrument matching parallelism — negligible at this scale.
