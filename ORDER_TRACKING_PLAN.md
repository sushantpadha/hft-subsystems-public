# Order Tracking Implementation Plan

## Background

Three distinct ID spaces, currently conflated:

| ID | Type | Assigned by | Carried in |
|----|------|-------------|------------|
| `ChildOrderId` | `uint64_t` | SOR (`next_token_id_++`) | `ChildOrder.child_id` |
| `user_order_token` | `char[14]` | `TcpVenueClient::send()` — formats `child_id` as `"%014llu"` | All OUCH inbound/outbound msgs |
| `OrderReferenceNumber` (ORN) | `uint64_t` | Exchange matching engine | ITCH msgs, `OrderAcceptedMessage.order_reference_number` |

Bridge moment: `OrderAcceptedMessage` carries **both** `user_order_token` (echo) and `order_reference_number` (new ORN). Currently discarded.

---

## Goal 1: Type clarity ✅

**File:** `common/include/hft/types.hpp`

Add aliases so ID spaces are named distinctly:
```cpp
using OrderReferenceNumber = uint64_t;
using ChildOrderId         = uint64_t;
```

Also add `std::hash<hft::Symbol>` specialization (needed for Goal 5's `unordered_map`):
```cpp
namespace std {
template<> struct hash<hft::Symbol> {
    size_t operator()(const hft::Symbol& s) const noexcept {
        uint64_t v; std::memcpy(&v, s.data(), 8);
        return std::hash<uint64_t>{}(v);
    }
};
}
```

---

## Goal 2: ORN flows through MDP ✅

**Files:** `common/include/hft/event.hpp`, `trading_firm/feed_handler/FeedHandler.cpp`

- Add `OrderReferenceNumber exec_orn{}` to `BookUpdate` (0 = not an execution)
- In FeedHandler: declare `OrderReferenceNumber orn{}` before the `std::visit` lambda, set it in all branches. After `build_update()`, set `update.exec_orn = orn` before calling `sink_.on_book_update(update)`

Both done correctly in current code.

---

## Goal 3: SOR builds ID bridge

**Files:** `trading_firm/sor/SmartOrderRouter.hpp`, `trading_firm/sor/SmartOrderRouter.cpp`

Add three maps, all under existing `lock_reference` mutex:
```cpp
std::unordered_map<hft::OrderToken, hft::ChildOrder>           pending_orders_;   // token → ChildOrder (pre-accept)
std::unordered_map<hft::OrderReferenceNumber, hft::ChildOrder> parent_to_child_;  // orn → ChildOrder (post-accept)
std::unordered_map<hft::OrderToken, hft::OrderReferenceNumber> token_to_orn_;     // token → orn
```

`OrderToken` keys require no heap allocation. `std::hash<OrderToken>` added to `types.hpp`.

**Token ↔ ChildOrderId conversion** (token is always `"%014llu"` of `child_id`):
```cpp
// ChildOrderId → OrderToken (in route_order, when building the key)
hft::OrderToken make_token(hft::ChildOrderId id) {
    hft::OrderToken tok{};
    std::snprintf(tok.data(), tok.size() + 1, "%014llu", (unsigned long long)id);
    return tok;
}

// char[14] from OUCH msg → OrderToken (in callbacks)
hft::OrderToken tok;
std::memcpy(tok.data(), msg.user_order_token, 14);

// OrderToken → ChildOrderId (if ever needed — parse ASCII decimal)
hft::ChildOrderId id = std::strtoull(tok.data(), nullptr, 10);  // tok is null-terminated (snprintf above)
```

Logic:
- `route_order`: lock, build `OrderToken` from `child_id` via `make_token`, store `tok → ChildOrder` in `pending_orders_`
- `on_order_accepted`: lock, build `OrderToken` from `msg.user_order_token` via memcpy, look up in `pending_orders_` → move to `parent_to_child_[orn]` + `token_to_orn_[tok]`, erase from `pending_orders_`
- `on_order_executed`: do NOT erase maps — only update slippage as today. Erase happens in `lookup_and_claim` (called by SE). Erasing here would cause SE's subsequent `lookup_and_claim` to get `nullopt`.
- `on_order_cancelled` / `on_order_rejected`: lock, build token via memcpy, look up `token_to_orn_` to get ORN, erase from all three maps (order dead, never claimed)

Add two query methods:
```cpp
std::optional<hft::ChildOrder> lookup_and_claim(hft::OrderReferenceNumber orn);
std::optional<hft::OrderReferenceNumber> get_orn_for_token(const hft::OrderToken& token);
```

`lookup_and_claim`: lock, find in `parent_to_child_`, erase from both `parent_to_child_` and `token_to_orn_`, return. Returns `nullopt` if already claimed (dedup).

`get_orn_for_token`: lock, look up `token_to_orn_`, return value or `nullopt`.

---

## Goal 4: Interface exposes lookup

**File:** `common/include/hft/interfaces/smart_order_router.hpp`

```cpp
virtual std::optional<ChildOrder> lookup_and_claim(OrderReferenceNumber orn) = 0;
virtual std::optional<OrderReferenceNumber> get_orn_for_token(const OrderToken& token) = 0;
```

---

## Goal 5: SE tracks position

**Files:** `trading_firm/strategy/SEContext.hpp`, `trading_firm/strategy/StrategyEngine.cpp`

`net_position_` already added to `SEContext`:
```cpp
std::unordered_map<hft::Symbol, int64_t> net_position_;
```
Positive = long, negative = short.

Two update sites in `StrategyEngine.cpp`:

**MDP path** — `on_book_update`:
```
if update.exec_orn != 0:
    order = sor_.lookup_and_claim(update.exec_orn)
    if order found:
        ctx_.net_position_[order.symbol] += (order.side == Buy ? +order.quantity : -order.quantity)
```

**OUCH path** — `on_order_executed`:
```
OrderToken tok; memcpy(tok.data(), msg.user_order_token, 14)
orn = sor_.get_orn_for_token(tok)
if orn found:
    order = sor_.lookup_and_claim(orn)
    if order found:
        ctx_.net_position_[order.symbol] += (order.side == Buy ? +order.quantity : -order.quantity)
```

`lookup_and_claim` is the dedup gate — whichever path fires first claims and erases; second path gets `nullopt` and skips.
