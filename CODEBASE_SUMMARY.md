# HFT Subsystems — Codebase Summary

## Project Overview

Two-cage simulation of a complete trading system:
- **Exchange Cage:** OrderEntryGateway, MatchingEngine, MDPublisher
- **Trading Firm Cage:** FeedHandler (FH), StrategyEngine (SE), SmartOrderRouter (SOR), RiskGateway

Design principle: modularity via virtual interfaces; optimization inside component boundaries.

---

## Core Interfaces

### IExecutionListener
`common/include/hft/interfaces/execution_listener.hpp`

```cpp
class IExecutionListener {
    virtual void on_order_accepted(const OrderAcceptedMessage&) = 0;
    virtual void on_order_executed(const OrderExecutedMessage&) = 0;
    virtual void on_order_cancelled(const OrderCancelledMessage&) = 0;
    virtual void on_order_rejected(const OrderRejectedMessage&) = 0;
};
```

Implemented by: `StrategyEngine`, `SmartOrderRouter`, `MomentumStrategy`, `MeanReversionStrategy`, `ExecutionReportRouter`

### IMarketDataSink
`common/include/hft/interfaces/market_data_sink.hpp`

```cpp
class IMarketDataSink {
    virtual void on_book_update(const BookUpdate& update) = 0;
};
```

Implemented by: `RiskFeedTap` (taps mid-price), `StrategyEngine`

### ISmartOrderRouter
`common/include/hft/interfaces/smart_order_router.hpp`

```cpp
class ISmartOrderRouter {
    virtual void route_order(const ParentOrder&, FixedVector<ChildOrder, 16>&) = 0;
    virtual void route_order(const CancelOrder&, FixedVector<CancelOrder, 16>&) = 0;
};
```

### IVenueState
`common/include/hft/interfaces/feed_handler.hpp`

Read side (SE access): `venue_id()`, `is_stale()`, `lookup_symbol()`, `build_update()`, `depth_at()`  
Write side (FH only): `add_order()`, `execute_order()`, `cancel_order()`, `set_stale()`

### IVenueClient
`common/include/hft/interfaces/venue.hpp`

```cpp
class IVenueClient {
    virtual SendResult send(const ChildOrder&) = 0;
    virtual SendResult send(const CancelOrder&) = 0;
};
```

Implemented by: `TcpVenueClient` in `trading_firm/main.cpp`

### IStrategy
`common/include/hft/interfaces/strategy.hpp`

```cpp
class IStrategy {
    virtual void set_router(ISmartOrderRouter*) = 0;
    virtual void on_update(const BookUpdate&) = 0;
};
```

### IRiskGateway
`common/include/hft/interfaces/risk_gateway.hpp`

```cpp
class IRiskGateway {
    virtual bool validate_order(const EnterOrderMessage&, char* out_reject_reason) = 0;
};
```

---

## Component Implementations

### FeedHandler
`trading_firm/feed_handler/FeedHandler.{hpp,cpp}`

**VenueSlot** (implements IVenueState):
- Holds `FixedVector<OrderBook, MAX_SYMBOLS> books_`
- `unordered_map<OrderId, SymbolId> orders_syms_` for fast order→symbol lookup
- `SequenceTracker seq_` — detects gaps, sets stale flag
- Stale recovery: K=3 contiguous good packets clears stale

**FeedHandler**:
- Owns `SymbolTable syms_` (interning)
- `FixedVector<VenueSlot, MAX_VENUES> states_`
- `handle_packet()` → `unframe()` (MoldUDP-lite) → `decode_message()` → update OrderBook → `sink_.on_book_update(BookUpdate)`

### StrategyEngine
`trading_firm/strategy/StrategyEngine.{hpp,cpp}`, `strategy/SEContext.hpp`

Implements: `IMarketDataSink`, `IExecutionListener`

**SEContext** — per-(venue, symbol) rolling state:
- `RollingBuffer<Price, WINDOW_FAST=4>` fast MA
- `RollingBuffer<Price, WINDOW_SLOW=16>` slow MA + flow buffer
- `persistence[]` counter, `baseline_stddev[]`
- `imbalance()`, `signed_flow()`, `mid()` accessors

**on_book_update()** flow:
1. Update SEContext (rolling buffers, imbalance)
2. Fan to all registered `IStrategy` via `s->on_update(BookUpdate)`

**on_order_*()** flow:
1. Fan to all `exec_listeners_` (strategies implementing IExecutionListener)

Registered strategies: `MomentumStrategy`, `MeanReversionStrategy`, `CrossVenueStrategy`, `OrderBookImbalance`

### SmartOrderRouter
`trading_firm/sor/SmartOrderRouter.{hpp,cpp}`

Implements: `ISmartOrderRouter`, `IExecutionListener`

- `route_order(ParentOrder)` → creates one ChildOrder per parent, assigns `next_token_id_`, stores `token_str → price` map for slippage tracking
- `on_order_executed()` → reads reference price from map, accumulates `total_slip_`
- Atomic metrics: `total_slip_`, `total_orders_`, `total_fills_`
- Future: multi-venue split based on liquidity/fees

### RiskGateway + RiskFeedTap
`trading_firm/risk_gateway/RiskGateway.{hpp,cpp}`, `RiskFeedTap.hpp`

**RiskGateway** validation rules:
1. Size: `order.shares <= max_shares_`
2. Price collar: within `collar_bps_` basis points of `reference_price_`
3. Rate limit: max `max_msgs_per_ms_` per 1ms window
4. Reject reasons: `"ERR_SIZE"`, `"ERR_PRICE"`, `"ERR_RATE"`

**RiskFeedTap** (IMarketDataSink):
- Sits between FeedHandler and StrategyEngine
- Extracts BBO mid → `risk_.set_reference_price(mid)` (skips if `has_gap`)
- Passes all updates downstream to StrategyEngine

### ExecutionReportRouter
`trading_firm/execution_report_router/ExecutionReportRouter.{hpp,cpp}`

Implements: `IExecutionListener`  
Fans execution reports to all registered `IExecutionListener*` (StrategyEngine, SOR)

---

## Order Book
`common/include/hft/order_book.hpp`

```
Template OrderBook<N=1024>:
  bids_: btree::map<Price, PriceLevel, std::greater<Price>>   // descending
  asks_: btree::map<Price, PriceLevel, std::less<Price>>       // ascending
  orders_: unordered_map<OrderId, Handle>
  pool: ObjectPool<OrderNode, N>   // intrusive doubly-linked list nodes

PriceLevel: { price, qty, head, tail }  // FIFO at each price
BBO: O(1) from begin() iterators
```

Operations: `add_order()`, `cancel_order()`, `execute_order()`, `get_bbo()`

---

## Protocol Codecs

### ITCH 5.0 (MoldUDP-lite)
`common/include/hft/protocol/itch_codec.hpp`

Wire: `[MoldUdpLiteHeader: seq_num(u64be) + msg_count(u16be)] [MessageHeader: len(u16be) + type(char)] [Body]`  
Types: `'A'` AddOrder, `'E'` OrderExecuted, `'D'` OrderCancel

### OUCH 4.2
`common/include/hft/protocol/ouch_codec.hpp`

Inbound: `EnterOrderMessage('O')`, `CancelOrderMessage('X')`  
Outbound: `OrderAcceptedMessage('A')`, `OrderExecutedMessage('E')`, `OrderCancelledMessage('C')`, `OrderRejectedMessage('J')`

---

## Core Types
`common/include/hft/types.hpp`

```cpp
using Symbol   = std::array<char, 8>;   // space-padded 8-byte ticker
using Price    = int64_t;               // scaled x10000 (4 decimal places)
using Quantity = uint32_t;
using OrderId  = uint64_t;
using VenueId  = uint8_t;
using SymbolId = uint16_t;
enum class Side : uint8_t { Buy, Sell };
enum class TimeInForce : uint8_t { Day, Ioc };
```

---

## Data Flow

### Forward Path: FH → SE → SOR

```
ITCH UDP Packet
  └→ FeedHandler::handle_packet()
       └→ unframe() → decode_message() → VenueSlot::add/execute/cancel_order()
            └→ sink_.on_book_update(BookUpdate)    [sink = RiskFeedTap]
                 ├→ risk_.set_reference_price(mid)
                 └→ StrategyEngine::on_book_update()
                      ├→ SEContext update (MA, flow, imbalance)
                      └→ strategy->on_update(BookUpdate)
                           └→ sor_.route_order(ParentOrder, children)
                                └→ venue->send(ChildOrder)    [TcpVenueClient]
                                     ├→ risk_.validate_order()
                                     └→ OUCH TCP → Exchange
```

### Return Path: Execution Reports → IExecutionListener callbacks

```
Exchange sends OUCH Accepted/Executed/Cancelled/Rejected
  └→ TcpVenueClient::recv_loop()
       └→ decode_*(msg) → exec_report_router_.on_order_*(msg)
            └→ ExecutionReportRouter fans to:
                 ├→ StrategyEngine::on_order_*()
                 │    └→ fans to exec_listeners_:
                 │         ├→ MomentumStrategy::on_order_executed()  → clear_pending()
                 │         └→ MeanReversionStrategy::on_order_executed() → clear_pending()
                 └→ SmartOrderRouter::on_order_*()
                      └→ accumulate fills/slippage atomics
```

### Symbol Lifecycle

```
First ITCH AddOrder for "AAPL    "
  └→ VenueSlot::add_order()
       └→ symtab_->intern(symbol) → SymbolId
            └→ OrderBook[SymbolId] created if absent

Strategy BBO access:
  └→ SEContext::book_index(venue_id, symbol_id)
       └→ flat index into updates/roll_fast/roll_slow arrays
```

---

## Wiring (main.cpp)

1. Create `RiskGateway(max_shares, collar_bps, max_msgs_per_ms)`
2. Create `ExecutionReportRouter`
3. Create `TcpVenueClient` → OUCH TCP connect → register to `ExecutionReportRouter`
4. Create `SmartOrderRouter(venue_details)`
5. Create `StrategyEngine(sor)`
6. Create + register strategies (`Momentum`, `MeanReversion`, `CrossVenue`, `OrderBookImbalance`)
7. Register `MomentumStrategy` + `MeanReversionStrategy` as `IExecutionListener` on SE
8. Register `StrategyEngine` + `SmartOrderRouter` on `ExecutionReportRouter`
9. Create `RiskFeedTap(StrategyEngine, RiskGateway)`
10. Create `FeedHandler(RiskFeedTap)`
11. UDP bind on signal_port → main loop: `FeedHandler::handle_packet()`

---

## Key Design Notes

- **Symbol interning:** FeedHandler owns SymbolTable; SE accesses via `IVenueState::lookup_symbol()`
- **Book index:** `book_index(venue_id, symbol_id)` flattens 2D to 1D for SEContext arrays
- **Stale recovery:** Gap → stale=true; 3 contiguous good seqs → stale=false
- **Order tracking in SOR:** `token_str → reference_price` map; slippage = exec_price - reference_price
- **Risk reference price:** Set asynchronously by RiskFeedTap from BBO mid; skipped on `has_gap`
- **Thread safety:** SOR metrics in atomics; rest is single-threaded hot path + TcpVenueClient recv thread
- **IExecutionListener fan-out:** Two-level fan — ExecutionReportRouter → StrategyEngine → per-strategy listeners

---

## File Reference

| Component | Header | Impl |
|-----------|--------|------|
| FeedHandler | `trading_firm/feed_handler/FeedHandler.hpp` | `.cpp` |
| StrategyEngine | `trading_firm/strategy/StrategyEngine.hpp` | `.cpp` |
| SEContext | `trading_firm/strategy/SEContext.hpp` | header-only |
| SmartOrderRouter | `trading_firm/sor/SmartOrderRouter.hpp` | `.cpp` |
| RiskGateway | `trading_firm/risk_gateway/RiskGateway.hpp` | `.cpp` |
| RiskFeedTap | `trading_firm/risk_gateway/RiskFeedTap.hpp` | header-only |
| ExecutionReportRouter | `trading_firm/execution_report_router/ExecutionReportRouter.hpp` | `.cpp` |
| OrderBook | `common/include/hft/order_book.hpp` | template header |
| IExecutionListener | `common/include/hft/interfaces/execution_listener.hpp` | interface |
| IMarketDataSink | `common/include/hft/interfaces/market_data_sink.hpp` | interface |
| ISmartOrderRouter | `common/include/hft/interfaces/smart_order_router.hpp` | interface |
| IVenueState | `common/include/hft/interfaces/feed_handler.hpp` | interface |
| IVenueClient | `common/include/hft/interfaces/venue.hpp` | interface |
| IStrategy | `common/include/hft/interfaces/strategy.hpp` | interface |
| ITCH codec | `common/include/hft/protocol/itch_codec.hpp` | header-only |
| OUCH codec | `common/include/hft/protocol/ouch_codec.hpp` | header-only |
| Event types | `common/include/hft/event.hpp` | header-only |
| Core types | `common/include/hft/types.hpp` | header-only |
