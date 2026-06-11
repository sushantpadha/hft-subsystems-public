# Matching Engine — Adopting the common `OrderBook`

How to rewrite the matching engine on top of `hft::OrderBook<N>` (common/), covering
the two private helpers (`do_enter`, `do_cancel`) and the three public OUCH entry
points (`process_order`, `process_cancel_order`, `process_replace_order`).

> Boundary: the matching/OUCH-translation logic in `exchange/matching/` is **your
> graded work**. `hft::OrderBook` and the domain types in `common/` are provided
> infra. This doc is the plan; you write the bodies.

---

## 0. The mental model

`hft::OrderBook<N>` is **passive storage** — it does add/cancel/execute/replace/bbo
but it does **not** decide what crosses. So the split is:

- **`OrderBook`** = the book data structure (btree price levels + intrusive FIFO +
  `ObjectPool`). Owns order storage, cancel index, BBO.
- **`MatchingEngine`** = the **matching driver + OUCH translator**. Reads OUCH wire
  messages, decides crossing (price-time priority), drives the book, emits OUCH
  responses into `MatchResult`.

Your engine no longer stores orders itself; it orchestrates the book.

---

## 1. Engine state after the swap

```cpp
static constexpr std::size_t N = 256;     // per-book pool depth (most books are shallow)
std::vector<hft::OrderBook<N>> books_;     // one per dispatch slot
std::vector<uint64_t>          keys_;      // dispatch table (UNCHANGED)
std::unordered_map<std::string, hft::OrderId> token_to_id_;  // token -> OrderId
uint64_t next_order_ref_{500000};          // doubles as the book OrderId
uint64_t next_match_id_{1000000};
```

- **Deleted:** `LimitOrder`, the parallel `bids`/`asks` `FixedVector`s, all manual
  sort/insert/erase. The book owns these now.
- **Kept:** `keys_`, `mask`, `find_sym`, `insert`, `key_val` — dispatch is unchanged.
- Includes: `hft/order_book.hpp`, `hft/types.hpp`.

---

## 2. The OrderId ⇄ token bridge

The book keys on `OrderId` (uint64); OUCH uses `user_order_token[14]`. Bridge:

- **`order_reference_number` IS the OrderId.** When you accept/rest an order, capture
  `uint64_t ref = next_order_ref_++;` — use `ref` (host-order) for the book and the
  token map; use `swap64(ref)` only when writing the OUCH message.
- `token_to_id_[token] = ref` on rest. Erase on full fill / cancel.
- Cancel/replace look up `token -> ref`, then call the book by `ref`.

---

## 3. Boundary glue (mechanical helpers)

```cpp
hft::Side  to_side(char c)       { return c == 'B' ? hft::Side::Buy : hft::Side::Sell; }
hft::Price to_price(uint32_t be) { return (hft::Price) hft::common::swap32(be); }
```

Rule: numbers are **big-endian on the wire**, **host-order inside the book**. Swap on
ingress (reading `order.price`/`shares`) and egress (writing OUCH fields). The book
never sees big-endian.

---

## 4. Helper split + the `clear()` rule

Three public methods, two reusable private helpers. **`clear()` is called exactly
once, at the public boundary** — so the helpers never clear, and replace can stack a
cancel + an enter into one `MatchResult`.

```cpp
// ---- private helpers (operate on out_result, never clear) ----
void do_enter(hft::Side side,
              hft::OrderId ref,
              hft::Price price,
              hft::Quantity qty,
              const char* token,                 // 14-byte OUCH user_order_token
              hft::OrderBook<N>& book,
              MatchResult& out_result);

void do_cancel(const char* token,                // 14-byte OUCH user_order_token
               hft::Quantity cancel_qty,         // 0 = full cancel
               MatchResult& out_result);         // looks up (OrderId, book) via token_to_id_

// ---- public overrides (the IMatchingEngine interface) ----
void process_order(
    const hft::protocol::ouch42::EnterOrderMessage& order,
    MatchResult& out_result) override;

void process_cancel_order(
    const hft::protocol::ouch42::CancelOrderMessage& cancel,
    MatchResult& out_result) override;

void process_replace_order(
    const hft::protocol::ouch42::ReplaceOrderMessage& replace,
    MatchResult& out_result) override;
```

Bodies, in one line each:
```
process_order        : out_result.clear(); do_enter(...);
process_cancel_order : out_result.clear(); do_cancel(cancel.user_order_token, cancel.shares, out_result);
process_replace_order: out_result.clear();
                       do_cancel(replace.existing_token, 0, out_result);
                       do_enter(/* from replace.replacement_token + terms */, out_result);
```

---

## 5. `do_enter` — match, then rest

### What is `do_enter`?

It is the **whole life of one incoming order**, in one function. When a new order
arrives, exactly one thing happens to every share of it: either it **trades** against
something already resting, or it **rests** in the book waiting for a future order. No
other outcome exists. `do_enter` carries out both halves:

1. **Match** — try to trade the incoming order against the opposite side, best price
   first, oldest order first (price-time priority). Each trade produces an
   `OrderExecuted` ('E') message.
2. **Rest** — whatever quantity didn't trade gets parked in the book as a new resting
   order, so a later order can hit it.

Think of `qty_left` as "shares of this order I still have to deal with." It starts at
the full order size, the match loop chips away at it, and whatever survives gets
rested. When `do_enter` returns, `qty_left` shares have all been accounted for — some
filled, the rest resting.

`do_enter` is *the matching algorithm*. `process_order` is just the wrapper that
decodes the OUCH message, picks the book, and calls `do_enter`.

### Why it lives in a helper (not in `process_order`)
So `process_replace_order` can reuse it: replace = cancel the old order + `do_enter`
the new one, both writing into the same `MatchResult`. If the matching lived inside
`process_order`, replace couldn't call it.

### The book API it drives
- `get_bbo()` → best bid/ask **price + size** (peek the top of the book).
- `front_order_id(Side)` → the `OrderId` of the **oldest order at the best price** on
  that side (who you trade against first).
- `execute_order(id, qty)` → trade up to `qty` against that resting order; returns an
  `ExecutionFill{price, qty}` and auto-removes the resting order if it hits 0.
- `add_order(side, id, price, qty)` → rest a new order in the book.

Steps (buy side; sell mirrors with `Side::Buy` + the bid book + the reversed price
test):

1. **Crossing loop** — while `qty_left > 0`:
   - `BBO b = book.get_bbo();`
   - stop if opposite side empty (`b.ask_size == 0`) **or** no cross
     (`limit_price < b.ask_price`).
   - `OrderId resting = book.front_order_id(Side::Sell);`  // head of the asks
   - `ExecutionFill f = book.execute_order(resting, qty_left);`
   - build the **aggressor** `OrderExecuted` ('E') from `f.price`/`f.qty`: swap32 the
     shares/price back to wire, `swap64(next_match_id_++)` for `match_number`,
     `liquidity_flag = 'R'`, copy the **incoming** order's token. Push to
     `out.executions`.
   - `qty_left -= f.qty;`  (loop re-reads BBO; book auto-removes a filled resting order)
2. **Rest remainder** — if `qty_left > 0`:
   - `uint64_t ref = next_order_ref_++;`
   - `book.add_order(to_side(side), ref, to_price(order.price), qty_left);`
   - `token_to_id_[token] = ref;`
3. **Build `accepted`** ('A') as today: `shares = order.shares` (original, big-endian),
   `order_reference_number = swap64(ref)`, `order_state = 'L'`, timestamp `hft::now()`.
   `out.accepted = acc;`

What changed vs the old loop: **`f.price` is already the resting price** (correct
price-time fill price — the book gives it to you), and there is **no manual
insert/erase** — `add_order`/`execute_order` handle ordering and removal.

> Resting-side ('A' maker) execution report is still deferred to the Exit Gateway
> phase. `do_enter` emits only the aggressor 'R' leg for now.

---

## 6. `do_cancel` — look up, then cancel

1. `auto it = token_to_id_.find(token);` — miss → reject (deferred global pass; for
   now leave `out` empty or set `rejected`).
2. **Full cancel** (`cancel_qty == 0` or ≥ remaining): `book.cancel_order(it->second);`
   then `token_to_id_.erase(it);`
3. **Partial cancel** (`0 < cancel_qty < remaining`): the book has no partial-cancel
   primitive — model it as `execute_order(id, cancel_qty)` semantics (reduces qty) OR
   `replace_order` to the smaller size. Decide and document. (Simplest first pass:
   support full cancel only; add partial when needed.)
4. Build `cancelled` ('C'): copy token, `canceled_shares = swap32(removed)`,
   `cancel_reason = 'U'`, timestamp. `out.cancelled = canc;`

---

## 7. The three public methods — field-by-field

`process_order` (from `EnterOrderMessage order`):
```
out_result.clear();
idx  = find_sym(symbol_int(order.stock));        // order.stock        char[8]
ref  = next_order_ref_++;
do_enter(to_side(order.buy_sell_indicator),      // order.buy_sell_indicator  'B'/'S'
         ref,
         to_price(order.price),                  // order.price        uint32 BE
         swap32(order.shares),                    // order.shares       uint32 BE
         order.user_order_token,                  // order.user_order_token  char[14]
         books_[idx],
         out_result);
```

`process_cancel_order` (from `CancelOrderMessage cancel`):
```
out_result.clear();
do_cancel(cancel.user_order_token,               // char[14]
          swap32(cancel.shares),                  // uint32 BE; 0 = full cancel
          out_result);
```

`process_replace_order` (from `ReplaceOrderMessage replace`):
```
out_result.clear();
do_cancel(replace.existing_token, 0, out_result);          // existing_token   char[14]
ref = next_order_ref_++;
do_enter(/* side comes from the cancelled order's stored side */,
         ref,
         to_price(replace.price),                           // replace.price    uint32 BE
         swap32(replace.shares),                             // replace.shares   uint32 BE
         replace.replacement_token,                          // replacement_token char[14]
         /* book found via the existing order's stored book_index */,
         out_result);
```

⚠️ **Cancel/replace carry only the token, not the stock** — so you cannot `find_sym`
to locate the book. Store the book alongside the id:
```cpp
struct OrderRef { hft::OrderId id; std::size_t book_index; hft::Side side; };
std::unordered_map<std::string, OrderRef> token_to_id_;   // token -> (id, book, side)
```
`do_cancel`/replace then look up `token_to_id_[token]` to get both the `OrderId` *and*
which `books_[book_index]` to call — no symbol needed. (Replace also needs the side to
re-enter on the right book; storing it here saves a deref.) **Lock this struct down
before coding `do_cancel`.**

---

## 8. Order of implementation + checkpoints

1. Header swap (`std::vector<OrderBook<N>>`, token map, deletes). Build.
2. Rewrite `do_enter`; wire `process_order`. **Run the 6 unit tests — must stay green.**
   This proves the storage swap preserved behavior.
3. Extend the token map to `(OrderId, book_index)`.
4. `do_cancel` + `process_cancel_order`. Add cancel tests.
5. `do_replace` via `do_cancel`+`do_enter` + `process_replace_order`. Add replace tests.
6. Benchmark vs the old FixedVector matching.

---

## 9. Edge cases / gotchas

- **Self-cross / token reuse:** a fully-filled order must be erased from `token_to_id_`
  (in the crossing loop when a resting order you own hits 0 — but you only erase
  *your* aggressor's token on full fill; resting-order cleanup is the book's job via
  `execute_order`). Keep the map in sync with the book or a stale token cancels the
  wrong (or a recycled) id.
- **`OrderId` 0 = sentinel** (`front_order_id` returns 0 when empty). Your refs start
  at 500000, so 0 never collides — but never pass 0 as a real id.
- **`clear()` once** at the public boundary (§4) or replace loses its `cancelled`.
- **Price is `int64_t`** in the book; OUCH price is `uint32` big-endian. Always go
  through `to_price`.
- **Memory:** `OrderBook<N>` is heavy; keep `N` modest and/or compact `books_` to real
  symbols so 2048 slots don't each carry a big pool.

---

## 10. Yours vs. AI-allowed

| Piece | Who |
|---|---|
| `do_enter` / `do_cancel` / `do_replace` bodies | **You** (graded) |
| Matching crossing logic, OUCH translation | **You** (graded) |
| token↔(OrderId, book) map wiring | **You** (graded) |
| `OrderBook` + `front_order_id` (common/) | shared infra |
| Unit tests for enter/cancel/replace | AI-allowed |
| `exchange/main.cpp` adapter to `MatchResult` | AI-allowed |
| Benchmark harness | AI-allowed |
