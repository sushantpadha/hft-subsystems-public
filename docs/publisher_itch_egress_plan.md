# Group 4 — MD Publisher / ITCH Egress: what to build and why

The public market-data side. Turns matches into the **ITCH 5.0** feed (UDP multicast)
that the Feed Handler (Group 1) consumes to rebuild the book. In the sharded-sequencer
model the ITCH production moves from the synchronous `PublishingEngine` adapter into the
**async worker → publisher** path.

---

## 0. What the feed IS (and why it's separate from OUCH)

- **OUCH** = private replies to the *submitting* client (Accept/Fill/Cancel), routed by
  `conn_id`. One per party.
- **ITCH** = the **public tape**: a single broadcast stream every participant sees, with a
  **monotonic, contiguous sequence number** so receivers can detect gaps. No `conn_id`.

They're different audiences, shapes, and transports (TCP unicast vs UDP multicast), so they
get **separate egress queues and separate consumers**. The publisher is the single consumer
of the ITCH side — which is what lets it stamp one clean monotonic seqno.

---

## 1. What already exists (`MarketDataPublisher`)

```cpp
class MarketDataPublisher {
    int socket_fd_; sockaddr_in dest_addr_{};
    std::atomic<uint64_t> next_seq_{1};            // the feed sequence number
    #include "MarketDataOrderPublisher.tpp"        // publish_order<T>(type, msg): frame + seqno + sendto
public:
    void publish_add_order(const itch50::AddOrderMessage&);             // 'A'
    void publish_execution(const itch50::OrderExecutedMessage&);        // 'E'
    void publish_execution_with_price(const OrderExecutedWithPriceMessage&); // 'C'
    void publish_cancellation(const itch50::OrderCancelMessage&);       // 'D'
};
```
`publish_order<T>` (the `.tpp`) is the wire path: prepend the MoldUDP/sequence framing,
stamp `next_seq_++`, `sendto` the multicast group. **That stays.** Your job is (a) make sure
that framing/seqno is correct and (b) feed it from the new async path with the right events.

---

## 2. The translation rules — `MatchResult` → ITCH (the core, with reasoning)

A `MatchResult` (host-order `Accept`/`Fill`/`Cancel`) becomes 0..N ITCH messages. The rules
are **not** 1:1 — three things matter:

### Rule A — `OrderExecuted`: ONE per trade, on the **Maker** leg
Every match yields **two** OUCH fills (taker + maker) but the public tape records **one
trade**. Emit exactly one ITCH execution per trade — iterate `result.executions` and emit
**only when `fill.role == Maker`** (there's exactly one maker leg per trade).

- `order_reference_number` = the **maker's** ref (the *resting* order being hit). Reasoning:
  ITCH `OrderExecuted` means "this resting order on the book just executed N shares" — it
  references the order that was *sitting* there, not the aggressor.
- Use `OrderExecuted` ('E') when the trade is at the resting order's **displayed** price
  (`fill.at_display_price`), else `OrderExecutedWithPrice` ('C'). Reasoning: ITCH assumes
  the resting order's displayed price; a trade at a different price must carry the price.
- `executed_shares` = `fill.shares`; `match_number` = `fill.match_id`.

> Why not emit on the taker leg? Because the taker (aggressor) order may never have been on
> the public book (it's brand new and may fully fill). The book only ever knew the resting
> order, so the tape reports the resting order executing.

### Rule B — `AddOrder`: only for the **resting remainder**, with the rested qty
Emit `AddOrder` **only if the incoming order has unfilled quantity that rests** on the book.

- **Do NOT** emit AddOrder for an order that fully matched — it never sat on the book, so
  the public never sees it "added." (The current synchronous `PublishingEngine` emits an
  AddOrder for *every* accept — that's a bug to fix here: it puts phantom orders on the
  reconstructed book.)
- `shares` = the **rested** quantity = `order_quantity − Σ(taker-leg shares)`, **not** the
  original `order_quantity`.
- `order_reference_number` = the incoming order's ref (`= seq`).

### Rule C — ordering: executions BEFORE the add
Within one `MatchResult`, push the `OrderExecuted`s **first**, then the `AddOrder` for any
remainder. Reasoning: the aggressor first consumes resting liquidity (those orders execute),
*then* whatever's left becomes a new resting order. Feed order must reflect that or the Feed
Handler's reconstructed book is transiently wrong.

### Rule D — `OrderCancel` on cancel; nothing on reject
- `result.cancelled` → `OrderCancel` ('D'), `canceled_shares` = how much left the book,
  `order_reference_number` = the cancelled order's ref.
- `result.rejected` → **no ITCH**. A reject is private to the submitter; nothing happened on
  the public book.

---

## 3. Endianness, timestamps, IDs (wire correctness)

- **ITCH wire is big-endian.** Every numeric field is swapped on the way out
  (`swap16`/`swap32`/`swap64`). The `MatchResult` structs are **host-order**, so swap when
  building the ITCH struct (the existing `PublishingEngine` shows the pattern).
- **Timestamp** is a 48-bit nanoseconds-since-midnight field — use the provided
  `store_48_bit_ts(field, ns_since_midnight(ts))`.
- **`stock_locate`** is the ITCH symbol index; map your symbol → locate id consistently with
  the Feed Handler's directory.
- IDs flow through host-order from the engine; swap when writing the ITCH field.

---

## 4. The async re-homing (the structural change)

Move ITCH production out of the synchronous adapter into worker → publisher:

1. **ITCH ring** (SPSC, one per worker) — element = a tagged ITCH event + (optionally) `seq`:
   ```cpp
   struct ItchEvent {
       hft::SeqNo seq;                                   // for optional global feed ordering
       std::variant<itch50::AddOrderMessage,
                    itch50::OrderExecutedMessage,
                    itch50::OrderExecutedWithPriceMessage,
                    itch50::OrderCancelMessage> msg;
   };
   using ItchRing = SpscRingBuffer<ItchEvent, 4096>;
   ```
2. **Worker** (`worker_loop`) — after building the OUCH responses, run the §2 translation
   and push `ItchEvent`s to its ITCH ring. (Today `worker_loop` is OUCH-only; this adds the
   ITCH push. The translation can be a free function `translate_itch(MatchResult, seq)`.)
3. **Publisher drain loop** (single consumer):
   ```cpp
   void publisher_loop(std::array<ItchRing, K>& itch, MarketDataPublisher& pub,
                       std::atomic<bool>& running) {
       ItchEvent e;
       while (running) for (std::size_t p = 0; p < K; ++p) {
           if (!itch[p].try_pop(e)) continue;
           std::visit([&](auto& m){ pub.publish(m); }, e.msg);   // dispatch to publish_*
       }
   }
   ```
   `next_seq_++` is stamped inside `publish_order` on drain → monotonic by construction.

**Why this shape:** single publisher consumer → one monotonic seqno, no contention. Per-symbol
feed order is preserved (each symbol lives in one partition, events pushed in `seq` order).
Cross-symbol interleaving varies, which is fine — the Feed Handler rebuilds per-symbol books.

---

## 5. Feed-sequence contract with the Feed Handler (Group 1)

- The seqno must be **monotonic and contiguous** (1,2,3,…) — that's how G1 detects a gap and
  marks its book stale. Stamp it in exactly one place (`publish_order`), on the single
  publisher thread. Never let two threads assign seqnos.
- **Backpressure:** if an ITCH ring fills, **drop + log** is acceptable (the feed has gap
  recovery; G1 will detect the gap). Do **not** block a worker on a full ITCH ring — that
  would stall matching. (Contrast OUCH: don't drop client order acks.)
- Decide message framing (MoldUDP-lite header + count + seqno) with G1 so the decoder
  matches. The codec/framing helper is in `common/` (`itch_codec` / the `.tpp`).

---

## 6. What's graded vs plumbing
- **Graded (yours, Group 4):** `MarketDataPublisher.cpp` — the UDP socket, MoldUDP framing,
  seqno stamping, `publish_order`. That's the assessed market-data subsystem.
- **Plumbing (node/shared):** the `ItchRing` type, the `translate_itch` function, the
  `publisher_loop` drain, the worker's ITCH push. We can write these with you.
- **Don't rebuild:** the `MatchResult`/`Fill` contract (done), the worker scaffolding (done).

---

## 7. Open decisions
1. **`stock_locate` assignment** — agree the symbol→locate map with G1 (feed directory).
2. **Framing** — MoldUDP-lite header shape + seqno placement (with G1).
3. **`OrderExecuted` vs `WithPrice`** — confirm `at_display_price` is set correctly by the
   engine (it's a `Fill` field); if always display-priced for plain limits, you mostly emit 'E'.
4. **AddOrder-on-rest fix** — confirm the feed should NOT show fully-filled aggressors (it
   shouldn't); compute rested qty = original − Σ taker shares.
5. **Global feed ordering** — per-symbol order is free; order-by-`seq` across symbols only if
   G1 needs a single causal stream (usually not).

---

## 8. Build checklist
1. Verify `MarketDataPublisher` framing/seqno is correct in isolation (send a known message,
   check bytes + monotonic seqno).
2. Add `ItchEvent` + `ItchRing` (common/ or alongside `exchange_queue.hpp`).
3. Write `translate_itch(MatchResult, seq) → small vector<ItchEvent>` applying §2 rules A–D.
4. Add the ITCH push to `worker_loop`; add `publisher_loop`.
5. Fix the AddOrder-on-rest + executions-before-add ordering (Rules B, C) — the current
   synchronous adapter gets both wrong; don't copy those bugs.
6. End-to-end: a cross trade → exactly one 'E' (maker ref), and a resting remainder → one 'A'
   with the rested qty, executions sequenced before the add.

## 10. FILE-BY-FILE BUILD MAP (what goes where)

> Reality check: `MarketDataPublisher` is **already complete** — ctor/socket (`.cpp`),
> `publish_add_order/execution/execution_with_price/cancellation` (`.hpp`), and
> `publish_order<T>` framing+seqno+`sendto` (`.tpp`). So most of your work is the egress
> ring + translation + drain loop, plus a tiny publisher addition for `std::visit`.

### File 1 — `common/include/hft/exchange_queue.hpp` (or new `itch_queue.hpp`) — ADD the ITCH element + ring
*Shared type (producer = worker, consumer = publisher). Plumbing.*
```cpp
#include "hft/itch_50.hpp"
struct ItchEvent {
    hft::SeqNo seq;                                   // optional: for global feed ordering
    std::variant<protocol::itch50::AddOrderMessage,
                 protocol::itch50::OrderExecutedMessage,
                 protocol::itch50::OrderExecutedWithPriceMessage,
                 protocol::itch50::OrderCancelMessage> msg;
};
using ItchRing = SpscRingBuffer<ItchEvent, kEgressDepth>;
```
Confirm those 4 ITCH structs are trivially copyable (they are — POD wire structs) so the
variant is ring-safe.

### File 2 — `exchange/publisher/ItchTranslate.hpp` (NEW) — the §2 rules
*Pure function: `MatchResult` (host-order) → `ItchEvent`s (big-endian). Plumbing; testable.*
```cpp
// out is a small buffer (e.g. FixedVector<ItchEvent, 130>); appends in FEED order.
void translate_itch(const MatchResult& r, hft::SeqNo seq, /*out*/ SomeVec<hft::ItchEvent>& out);
```
What it does (Rules A–D), **in this order**:
1. **Executions first** — for each `fill` with `role == Maker`: build `OrderExecuted` (or
   `OrderExecutedWithPrice` if `!at_display_price`), `order_reference_number = fill.order_reference_number`
   (the resting/maker order), swap all numeric fields, `store_48_bit_ts`. Append.
   *(Skip Taker legs — that's the per-trade dedup.)*
2. **Then AddOrder** — if `r.accepted` and `rested = accepted.order_quantity − Σ(Taker fill.shares) > 0`:
   build `AddOrder` with `shares = rested`, `order_reference_number = accepted.order_reference_number`,
   side/symbol/price from `accepted`. Append.
3. **Cancel** — if `r.cancelled`: build `OrderCancel`, `canceled_shares`, ref. Append.
4. **Reject** — nothing.
All endian swaps + `stock_locate` mapping live HERE (host → ITCH wire).

### File 3 — `exchange/sequencer/Sequencer.hpp` — EXTEND `worker_loop`
*Add an ITCH ring param; after the OUCH pushes, translate + push ITCH. Node plumbing.*
```cpp
void worker_loop(MatchingEngine& engine, hft::PartitionRing& in,
                 hft::OuchRing& ouch, hft::ItchRing& itch, std::atomic<bool>& running);
// ... after the OUCH pushes:
SomeVec<hft::ItchEvent> evs;
translate_itch(r, w.seq, evs);
for (auto& e : evs) while(!itch.try_push(e) && running) { /* ITCH full → could drop+log */ }
```

### File 4 — `exchange/publisher/PublisherLoop.hpp` (NEW) — the drain consumer
*Single consumer: drain K ITCH rings → dispatch to the typed `publish_*`. Plumbing.*
```cpp
void publisher_loop(std::array<hft::ItchRing, K>& itch, MarketDataPublisher& pub,
                    std::atomic<bool>& running) {
    hft::ItchEvent e;
    while (running) for (std::size_t p = 0; p < K; ++p) {
        if (!itch[p].try_pop(e)) continue;
        std::visit([&](auto& m){ pub.publish(m); }, e.msg);   // needs File 5
    }
}
```

### File 5 — `MarketDataPublisher.hpp` — ADD overloaded `publish(...)` (tiny, GRADED side)
*So `std::visit` dispatches cleanly. Thin wrappers over the existing methods:*
```cpp
void publish(const itch50::AddOrderMessage& m)            { publish_add_order(m); }
void publish(const itch50::OrderExecutedMessage& m)       { publish_execution(m); }
void publish(const itch50::OrderExecutedWithPriceMessage& m){ publish_execution_with_price(m); }
void publish(const itch50::OrderCancelMessage& m)         { publish_cancellation(m); }
```
(Or skip these and put the type-dispatch in `publisher_loop` with `if constexpr`. Overloads
are cleaner.)

### File 6 — `exchange/main.cpp` — WIRE (part of the Section-6 blueprint)
```cpp
std::array<hft::ItchRing, K> itch;
// workers get std::ref(itch[p]);
std::thread pub_t(publisher_loop, std::ref(itch), std::ref(publisher), std::ref(running));
```
And **remove the ITCH translation from the old `PublishingEngine` adapter** once this path
is live (it moves into `ItchTranslate.hpp`, with the dedup/rest fixes).

### Graded vs plumbing
- **Graded (yours, G4):** `MarketDataPublisher.{hpp,cpp,.tpp}` — already mostly done; you add
  the 4 `publish(...)` overloads (File 5) and confirm framing/seqno.
- **Plumbing (we can co-write):** Files 1–4, 6 (ring type, translate, worker push, drain loop, wiring).

### Build order
1. File 1 (ItchEvent/ItchRing) — compiles standalone.
2. File 2 (`translate_itch`) + a unit test: feed a known `MatchResult` → assert exactly one
   'E' (maker ref) per trade, one 'A' with rested qty, executions before add.
3. File 5 (publish overloads).
4. Files 3, 4 (worker push + drain loop).
5. File 6 wiring; delete ITCH out of the old adapter.

## 9. The reasoning in one paragraph
The feed is the *public truth* of what happened on the book, in order, gap-detectably. A
match reduces/removes resting liquidity (→ one `OrderExecuted` per trade, referencing the
resting order) and may add a new resting order (→ one `AddOrder` for the remainder, after the
executions). It must NOT double-count a trade (that's why one event per trade, not per OUCH
leg) and must NOT advertise orders that never rested (no AddOrder for fully-filled
aggressors). One single-threaded publisher stamps the monotonic seqno so the Feed Handler can
trust order and detect loss.
```
