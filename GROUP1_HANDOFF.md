# Group 1 — Feed Handler + Strategy Engine Design

TAG: v1, 9/6

**Authors:** Sushant, Arivoli, Jithin  
**Files owned:** `trading_firm/feed_handler/`, `trading_firm/strategy/`  
**Audience:** all groups, especially Group 5 (interfaces) and Group 3 (SOR)

---

## A. Overview of Design Themes

**Venue tracking.** One FeedHandler instance, one epoll loop, multiple venue UDP sockets registered on it. FH maintains a `VenueState` struct per venue internally — each holds its own L3 book, BBO cache, sequence tracker, and stale flag. When a packet arrives, FH identifies the source venue from the socket fd, routes to the correct `VenueState`, updates the book, and pushes `BboUpdate` with `venue_id` set. SE sees a single `IMarketDataSink` callback stream tagged by venue. Every market data event must carry `venue_id` — without it, cross-venue arb is impossible. Orders going out must carry `preferred_venue_id` so SE can direct each arb leg to a specific venue.

**SE needs real state.** The current SE stub has none. At minimum it needs a per-`(venue, symbol)` BBO cache so it can compare prices across venues on every update. It also needs a reference to the single FH to pull L2 depth per venue when a BBO signal warrants a closer look (e.g. confirming arb spread has real size behind it, not a 1-lot).

**FH exposes the book, not just BBO.** Pushed BBO is enough for the common case. For depth — top-N level sizes needed by imbalance and arb confirmation — SE pulls directly from FH via a read-only `get_book()` accessor. Safe in the single-threaded prototype since SE reads only during the FH callback (same call stack).

**Normalize types once, use everywhere.** Price is raw ITCH wire units (1 tick = 1/10,000 dollar, no conversion). Symbol is the raw 8-byte wire value including trailing spaces, compared as full 8 bytes. SOR and Risk must use the same conventions — this is a cross-group contract.

**Staleness handling.** A sequence gap means the book may have missed orders and is no longer reliable. FH marks the affected book stale and keeps pushing updates with `is_stale=true` — SE decides whether to suppress signals, not FH. Stale clears after **K=3 consecutive contiguous sequences** without another gap. One good packet is insufficient since gaps often come in bursts.

**Single-threaded prototype first.** FH uses epoll for the UDP socket. On each packet event: `handle_packet` → `on_bbo_update` → `route_order` → TCP send — all synchronous, all on the epoll thread. No locks, no queues, no context switches. The only risk is a blocking TCP write stalling the epoll loop; acceptable for v1 on loopback/LAN. v2 moves the sender to a separate thread via SPSC.

---

## B. Interface Change Requests — Action Required Before Freeze

**Group 5 must approve and merge both before interface freeze.**

### BboUpdate — add three fields

```cpp
// hft/event.hpp
struct BboUpdate {
    Symbol   symbol{};
    Price    bid_price{};
    Quantity bid_size{};
    Price    ask_price{};
    Quantity ask_size{};
    VenueId  venue_id{};       // which FeedHandler/venue published this
    bool     is_stale{false};  // K=3 contiguous sequences not yet seen since last gap
    uint64_t recv_ns{0};       // nanosecond timestamp of packet receipt
};
```

Without `venue_id`, SE cannot distinguish venues — cross-venue arb impossible.

### ParentOrder — add venue and TIF fields

```cpp
// hft/interfaces/smart_order_router.hpp
struct ParentOrder {
    Symbol      symbol;
    Side        side;
    uint32_t    qty;
    Price       limit_price;           // ceiling; SE sets to ask_price for aggressive
    TimeInForce tif{TimeInForce::Day}; // Ioc = cross spread now; Day = work passively
    VenueId     preferred_venue_id{};  // 0 = SOR picks based on liquidity
};
```

`TimeInForce` already exists in `hft/types.hpp`. Maps 1:1 to OUCH wire field — SOR passes it through directly, no translation.

SE usage:
- Arb leg: `tif = Ioc`, `limit_price = ask_price`, `preferred_venue_id = target_venue`
- Momentum/mean reversion: `tif = Day`, `limit_price = signal_price`, `preferred_venue_id = source_venue`

Each arb signal fires two `route_order` calls — one per leg, one venue each.

### VenueId — new type

```cpp
// hft/types.hpp
struct VenueId {
    uint8_t value{0};
    friend bool operator==(const VenueId&, const VenueId&) = default;
};
```

---

## C. Core Decisions

---

### 1. Order ID → Book Lookup

`OrderExecutedMessage ('E')` and `OrderCancelMessage ('D')` carry only `order_reference_number` — no symbol, no side. Book is split per-symbol and per-side.

**Decision:** on `add_order`, insert into fixed-capacity open-addressing hash table:

```
order_id (uint64_t) → { symbol_idx: uint8_t, side: Side, price: Price }
```

65536 slots, linear probing, sized at startup. No heap allocation after init.

**Gotcha:** `order_reference_number` is 64-bit — direct array indexing impossible. Never use `std::unordered_map`; heap-allocates on insert, violates no-alloc rule on hot path.

---

### 2. Book Structure

`FixedVector<T,N>` is provided infrastructure in `common/include/hft/fixed_vector.hpp` — Group 5 owns it and it is trusted/complete. FeedHandler uses it directly; do not reimplement.

Flat `FixedVector<PriceLevel, 512>` per side, sorted on insert via `std::lower_bound`.

- Bids: **high → low**. BBO = `bids[0]`.
- Asks: **low → high**. BBO = `asks[0]`.
- `PriceLevel`: `FixedVector<Order, 128>` + `uint32_t total_qty` (running sum).

`get_bbo()` = O(1). Insert = O(n), n small, cache-local.

**Alternative for Week-5 comparison (Team B):** pre-allocated node pool + hash index → O(1) insert/cancel, `io_uring` networking. Group 1 is Team A.

---

### 3. Price Convention

`Price.ticks` = raw ITCH wire units. **1 tick = 1/10,000 dollar.**

```
ITCH field: 1005000  →  Price{1005000}  =  $100.5000
```

No conversion at parse time. SE, SOR, and Risk all use the same scale.

**Cross-group contract:** SOR and Risk must adopt this. Record it in your own design doc.

---

### 4. Symbol Normalization

Raw wire bytes verbatim — 8 chars, right-padded with spaces. Compare via `Symbol::operator==` (full 8-byte compare).

**Gotcha:** never strip trailing spaces at any point. `AddOrderMessage.stock[8]` is `memcpy`'d from wire including padding. Stripping on store but not on lookup (or vice versa) causes silent book miss — order never found on execute/cancel, book silently diverges.

---

### 5. Stale Book Policy

On `SeqStatus::Gap` from `SequenceTracker::observe()`:

- Set `book.is_stale = true`, log gap to stderr.
- Continue processing the received (post-gap) packet normally.
- Track contiguous-sequence counter per book.
- After **K=3 consecutive contiguous sequences**: clear `is_stale = false`.

FeedHandler **always pushes** `on_bbo_update` regardless of staleness. `BboUpdate.is_stale` carries the flag. SE owns suppression — if stale, skip venue in arb spread calculations.

**Why K=3:** a single good packet is insufficient; real gaps often fragment and a second drop follows immediately. K=3 gives confidence the feed is stable before re-enabling trading on that venue.

**New public method on FeedHandler** (required by test `GapDetectionFlagsStaleBook`):
```cpp
bool is_stale(const Symbol& symbol) const;
```

---

### 6. FeedHandler → StrategyEngine Data Access

**Push (primary):** `on_bbo_update(BboUpdate)` after every book mutation. SE gets `venue_id`, `is_stale`, `recv_ns` inline.

**Pull (secondary, depth):** SE holds `const FeedHandler*` per venue. During the callback (same thread, same call stack), SE calls:

```cpp
const LimitOrderBook* FeedHandler::get_book(VenueId, const Symbol&) const;
```

Safe — single-threaded, no race. SE reads L2 depth only when BBO signal warrants it.

**Gotcha:** `IFeedHandler::get_bbo(const Symbol&)` returns `const BboUpdate&`. FeedHandler must cache a `BboUpdate` per book, updated on each mutation. Never return a reference to a local.

---

### 7. IExecutionListener

SE must implement `IExecutionListener`. Interface not yet in `common/`. Inferred from `FillReport` in `hft/event.hpp`:

```cpp
class IExecutionListener {
public:
    virtual void on_fill(const FillReport& fill) = 0;
    // likely also: on_accepted, on_cancelled, on_rejected
};
```

> !!! AYO

**CRITICAL — blocks SE header:** `StrategyEngine.hpp` inherits from both `IMarketDataSink` and `IExecutionListener`. Cannot finalize SE's class declaration until Group 5 freezes `IExecutionListener`. Coordinate with Group 5 before writing SE's `.hpp`.

---

### 8. StrategyEngine State

Minimum for cross-venue arb prototype:

```cpp
BboUpdate                                venue_bbo_[MAX_VENUES][MAX_SYMBOLS];
const trading::feed::FeedHandler*        feed_handler_;  // single FH, pull depth by (venue_id, symbol)
```

Arb signal: `venue_bbo_[A][s].bid_price > venue_bbo_[B][s].ask_price`, both `!is_stale`, both non-zero size.

Multi-leg execution: speculative — two `route_order` calls, one per leg, no wait for ack. Position tracking deferred to v2 when `IExecutionListener` is wired.

---

### 9. BBO Publish Frequency

Publish after **every** book mutation — no change-detection filter.

SE callback is cheap and synchronous. Filtering adds a branch and complicates stale-push logic. Publish-on-change is a v2 optimization — measure first.

---

### 10. SOR Role in This System

For all four strategies, SE already specifies venue (`preferred_venue_id`) and execution intent (`tif`). SOR's only non-trivial job is venue selection when `preferred_venue_id = 0` — pick the venue with best price/liquidity from last known BBO.

- **Momentum / mean reversion:** signal is on one venue's book, order goes back to that venue. No splitting, no routing intelligence.
- **Cross-venue arb:** SE pre-selects both legs' venues. SOR is a dispatcher.

Splitting orders across venues (liquidity aggregation) and TWAP/VWAP scheduling are §6 stretch goals — irrelevant for sub-millisecond signal trading where edge decays before a second slice could fill. Group 3 should note this scoping.

---

### RiskGateway Reference Price — Group 4 issue

`RiskGateway::set_reference_price(Price)` exists but is never called anywhere. Without it, collar check compares order price against `Price{0}` — either rejects everything or passes everything depending on implementation.

Per README §1, Risk sits inside `IVenueClient`, not SE. SE has no direct reference to `RiskGateway`. The fix belongs to Group 4: `TcpVenueClient` should pass the latest BBO mid/ask into Risk before each `validate_order` call, or Risk should subscribe to `IMarketDataSink` directly.

**SE should not hold a `RiskGateway&` reference** — that breaks the ownership chain (`Strategy → SOR → IVenueClient → Risk`). Flag to Group 4.

---

## D. v2 Ideas — Keep in Mind

**Threading.** Each subsystem on a pinned thread. Hand-off via `SpscRingBuffer<T,N>` (scaffolded in `common/`):

```
FeedHandler thread  --SpscRingBuffer<BboUpdate>-->   StrategyEngine thread
StrategyEngine      --SpscRingBuffer<ParentOrder>-->  SOR thread
```

`push` = store-release. `pop` = load-acquire. Removes synchronous TCP write from hot path.

**Additional data for all four strategies.** Current push path carries only BBO. Three of four signals need more:

| Signal | Additional data needed |
|---|---|
| Cross-venue arb | `venue_id` + `recv_ns` — already in v1 BboUpdate |
| Order-book imbalance | L2 depth: top-N bid/ask volumes per level. Pulled via `get_book()` in v1; consider pushing a `DepthUpdate` in v2 to avoid pull latency |
| Momentum | Trade history: executed price + aggressor side + size per fill. Needs `on_trade(TradeEvent)` added to `IMarketDataSink` or a separate `ITradeListener` |
| Mean reversion | Rolling mid + deviation. Derivable from BBO history in SE, but requires SE to maintain a rolling window — add `MidHistory` state in v2 |

**Shared flow-measurement component.** Imbalance, momentum, and mean reversion all need "is this move backed by aggressive flow?" Implement once as a reusable `FlowMeter` struct inside SE — tracks net aggressor volume over a sliding window. All three strategies query it rather than each maintaining separate flow state.

**`IExecutionListener` wiring.** Once Group 5 delivers it, SE gains open-order state — enables leg-2 hedge-or-cancel on partial fills and prevents duplicate arb signals while positions are open.
