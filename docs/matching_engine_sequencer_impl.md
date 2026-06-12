# Matching Engine — Sequencer Migration Implementation Plan (engine side)

**Assumed architecture:** one matching thread drains per-connection ingress rings and
calls the engine; the engine is therefore **single-threaded** (locks removed). The engine
produces a `MatchResult`; the matching thread (downstream, not here) fans it to the OUCH
and ITCH egress rings. This doc covers ONLY the engine (`MatchingEngine.{hpp,cpp}`) plus
the `common/` interface bits it depends on.

We implement section by section. Each section: **Goal → Changes → Why → Verify.**

---

## Section 0 — Prereq interface changes (`common/`, freeze with G3/G4)

**Goal:** give the engine the fields it needs to route responses, before touching the engine.

**Changes:**
1. `common/include/hft/types.hpp` (or the queue header): `using ConnId = uint32_t;`
2. `common/include/hft/interfaces/matching_engine.hpp` — add `conn_id` to `Fill`:
   ```cpp
   struct Fill {
       /* ...existing... */
       hft::Timestamp timestamp;
       hft::ConnId    conn_id;     // ← ADD: destination connection for THIS fill leg
   };
   ```
3. Same file — `IMatchingEngine` gains `ConnId` on both entry points:
   ```cpp
   virtual void process_order(const protocol::ouch42::EnterOrderMessage&,
                              ConnId conn_id, MatchResult&) = 0;
   virtual void process_cancel_order(const protocol::ouch42::CancelOrderMessage&,
                                     ConnId conn_id, MatchResult&) = 0;
   ```

**Why:** a single match produces two fills to two different connections, so `Fill` must
carry its own destination; the engine needs `conn_id` to stamp the aggressor and to store
on resting orders.

**Verify:** `common` compiles; downstream (`main.cpp`, tests) will break on the new
signature — that's expected, fixed in later sections.

---

## Section 1 — Header: rip out concurrency, add conn-id state

**Goal:** revert to single-threaded; add the maps that route resting fills.

**Changes (`MatchingEngine.hpp`):**
```cpp
// REMOVE:
//   struct alignas(64) PaddedMutex { std::mutex m; };
//   std::vector<PaddedMutex> book_locks_{symbols};
//   std::mutex token_mtx_;
//   #include <atomic> / <mutex>   (if now unused)

// REVERT to plain integers (single-threaded — no atomics needed):
uint64_t next_match_id_{1000000};
uint64_t next_order_ref_{500000};

// EXTEND the resting-order record with the owner's connection:
struct OrderRef { hft::OrderId id; std::size_t book_idx; hft::Side side; hft::ConnId conn_id; };
std::unordered_map<std::string, OrderRef> token_to_id_;       // token  -> ref (+conn)

// ADD: OrderId -> conn, for tagging the MAKER leg when a resting order is hit:
std::unordered_map<hft::OrderId, hft::ConnId> id_to_conn_;

// do_enter gains conn_id (and drops book_idx only if you no longer need it — you DO,
// to store in OrderRef, so keep it):
bool do_enter(hft::Side S, hft::OrderId ref, hft::Price P, hft::Quantity Q,
              const char* token, std::size_t book_idx, hft::ConnId conn_id,
              hft::OrderBook<N>& book, MatchResult& out_result);
```

**Why:** single consumer ⇒ no data races ⇒ locks/atomics are dead weight. `id_to_conn_`
is the lookup that lets a fill against a resting order be addressed to its owner.

**Verify:** header compiles in isolation (`process_*` defs will mismatch until Section 3-4).

---

## Section 2 — `process_order`: signature + de-lock + conn-id

**Goal:** new signature, no lock blocks, pass conn-id down.

**Changes (`MatchingEngine.cpp`):**
- Signature: `void MatchingEngine::process_order(const EnterOrderMessage& order, hft::ConnId conn_id, MatchResult& out)`.
- Delete the `std::lock_guard<std::mutex> lk(book_locks_[idx].m)` scope — call `do_enter`
  directly (single-threaded).
- Delete the separate token-map insert under `token_mtx_` (lines ~207-209) — `do_enter`
  now owns the resting-order bookkeeping again (Section 4), since there's no lock-ordering
  constraint anymore.
- Keep the unknown-symbol guard and `BadPrice` guard.
- Pass `conn_id` into `do_enter`.

**Shape:**
```cpp
out.clear();
auto idx = find_sym(mix(symbol_int(order.stock)));
if (idx == (size_t)-1) { /* Reject UnknownOrder */ return; }
hft::Price px = to_price(order.price);
if (px <= 0)           { /* Reject BadPrice */ return; }
auto ref = next_order_ref_++;
do_enter(to_side(order.buy_sell_indicator), ref, px,
         hft::common::swap32(order.shares), order.user_order_token,
         idx, conn_id, books_[idx], out);
```

**Why:** no contention ⇒ straight-line code; the lock dance and split-insert collapse away.

**Verify:** compiles once `do_enter` (Section 4) matches.

---

## Section 3 — `process_cancel_order`: signature + de-lock + conn cleanup

**Goal:** new signature, no locks, keep `id_to_conn_` in sync.

**Changes:**
- Signature adds `hft::ConnId conn_id` (unused for routing the cancel ack itself — the
  ack goes to the submitter — but keep it for symmetry / future use).
- Remove both `token_mtx_` blocks and the `book_locks_` block — straight-line:
  ```cpp
  out.clear();
  std::string key(order.user_order_token, 14);
  auto it = token_to_id_.find(key);
  if (it == token_to_id_.end()) { /* Reject UnknownOrder */ return; }
  OrderRef r = it->second;
  if (!books_[r.book_idx].cancel_order(r.id)) return;
  token_to_id_.erase(it);
  id_to_conn_.erase(r.id);                 // ← keep the maker-routing map clean
  /* build Cancel into out */
  ```

**Why:** single-threaded ⇒ no lock ordering ⇒ the lookup/cancel/erase run inline. Erasing
`id_to_conn_` prevents a stale conn from being attached to a recycled OrderId later.

**Verify:** cancel test still passes.

---

## Section 4 — `do_enter`: conn-id, resting bookkeeping, MAKER-leg fills

**Goal:** the core change — emit both fill legs, each routed; store conn on rest.

**Changes (per side; buy shown, sell mirrors):**

For each match in the loop:
```cpp
hft::OrderId resting_id = book.front_order_id(hft::Side::Sell);     // before execute
hft::ConnId  resting_conn = 0;
if (auto c = id_to_conn_.find(resting_id); c != id_to_conn_.end()) resting_conn = c->second;

hft::ExecutionFill f = book.execute_order(resting_id, qty_left);
uint64_t mid = next_match_id_++;

Fill taker{};                       // aggressor leg
taker.order_reference_number = ref;
taker.shares = f.qty;  taker.price = f.price;  taker.match_id = mid;
taker.role = hft::LiquidityRole::Taker;  taker.conn_id = conn_id;
std::memcpy(taker.user_order_token.data(), token, 14);
out.executions.push_back(taker);

Fill maker{};                       // resting leg → routed to the resting owner
maker.order_reference_number = resting_id;
maker.shares = f.qty;  maker.price = f.price;  maker.match_id = mid;   // SAME match_id
maker.role = hft::LiquidityRole::Maker;  maker.conn_id = resting_conn;
// maker.user_order_token: ideally the resting order's token — see note
out.executions.push_back(maker);

if (/* resting order fully filled */) id_to_conn_.erase(resting_id);   // it left the book
qty_left -= f.qty;
```

Rest-remainder block (both branches):
```cpp
if (qty_left > 0) {
    book.add_order(S, ref, limit_price, qty_left);
    token_to_id_[std::string(token,14)] = { ref, book_idx, S, conn_id };
    id_to_conn_[ref] = conn_id;                       // ← so future fills route to us
}
```

Accept: unchanged except it's stamped for the submitter (already has the token); no conn
needed on Accept (matching thread tags it from the WorkItem).

**Why:** the maker leg is the resting owner's execution report — undeliverable in the old
synchronous model, now routable because it carries `resting_conn`. Same `match_id` ties the
two legs to one trade (the ITCH side will dedup to a single feed event downstream).

**Open detail — maker token:** the resting order's `user_order_token` isn't stored in the
common `OrderBook` (it keys on `OrderId`). To put the right token on the maker `Fill`,
either (a) store token in `id_to_conn_`'s value (make it `OrderId -> {ConnId, OrderToken}`),
or (b) accept that the maker leg carries the OrderId only and the client maps it back.
Decide in this section.

**Verify:** new test — two clients, A rests, B crosses → `executions` has 2 fills with
distinct `conn_id`s, same `match_id`, roles Taker/Maker.

---

## Section 5 — Fix the ripple (callers/tests)

**Goal:** get the tree compiling + green again.

**Changes:**
- `exchange/main.cpp` `PublishingEngine`: forward the new `conn_id` param; for now it can
  pass a fixed `conn_id` or thread it from its caller. (Node plumbing.)
- `tests/unit/test_matching_engine.cpp`: pass `conn_id` (e.g. `1`) to every `process_*`
  call; the existing 8 assertions are unchanged except where you now expect 2 fills per
  match (the maker leg) — update `executions.size()` expectations.

**Verify:** full `ctest` matching tests green; ASan clean (TSan now trivially clean —
single-threaded).

---

## Section 6 — New tests for the new behavior

- **MakerLegRouted:** A (conn 1) rests, B (conn 2) crosses → 2 fills, taker.conn_id==2,
  maker.conn_id==1, equal match_id.
- **CancelClearsConnMap:** rest, cancel, then a crossing order → no stale maker fill.
- **(Optional) ReplayDeterminism:** feed a fixed scripted sequence twice → identical
  `MatchResult` stream. (This one really lives at the sequencer level, but a single-thread
  engine makes it trivially true.)

---

## Section index (we'll do these in order)

0. common/ interface prereqs
1. header: de-lock + conn state + maps
2. `process_order`: signature, de-lock, conn-id
3. `process_cancel_order`: signature, de-lock, conn cleanup
4. `do_enter`: maker-leg fills + resting bookkeeping  ← the meat
5. ripple fixes (main.cpp, tests)
6. new tests

## Cross-cutting decisions to settle first
- **Maker token** on the maker `Fill` (Section 4 open detail): store token in the conn map, or OrderId-only?
- **conn_id on `Accept`/`Cancel`/`Reject`?** Plan says no (matching thread tags from WorkItem). Confirm.
- **Backpressure / ITCH dedup** — downstream, not engine; noted in `sequencer_changes_report.md`.
