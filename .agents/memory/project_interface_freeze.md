---
name: project-interface-freeze
description: "v1 interface freeze decisions made June 2026 (flow fields, set_router, symbol padding, SymbolTable)"
metadata: 
  node_type: memory
  type: project
  originSessionId: 796dfbed-083b-4131-9652-c112756eaadb
---

Decisions settled for the v1 interface freeze (committed on `update-interface`, June 10 2026):

- Type safety deliberately dropped: `Price`/`Quantity`/`OrderId`/`Symbol` are plain `using` aliases — all groups agreed, do not re-litigate.
- `BookUpdate` carries flow fields (`last_trade_price`, `last_trade_qty`, `aggressor_side`); `last_trade_qty == 0` = non-trade update. IVenueState tracks book only; derived analytics are SE responsibility.
- `BookUpdate::has_gap` = sequence-gap flag; `IVenueState::is_stale()` = venue staleness. Two distinct concepts.
- `IStrategy::set_router()` called once by host before first `on_update`; on_update carries market data only.
- Symbols are space-padded (ITCH stock field convention) — always build via `make_symbol`, never `Symbol{"X"}` brace-init (zero-padded, won't match wire).
- All cross-boundary timestamps from `hft::now()` (steady_clock).
- `IExecutionListener` is Group 5's deliverable, still missing — blocks fill/position tracking in strategies.
- User's work plan lives in `trading_firm/strategy/TODO.md`. Related: [[project-arch]]
