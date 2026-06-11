# Strategy Work Plan

## 0. Housekeeping
- Commit the pending `trading_firm/` fallout (has_gap rename, depth_price stub, strategy scaffold) — common is already committed on `update-interface`.
- PR description: one line flagging that `IExecutionListener` (Group 5) is missing and blocks fill/position tracking.

## 1. Fix bugs
- `SEContext::update` writes `updates[vid]` **before** the bounds check; venue_id comes off the wire, so bounds-check for real (not `assert`) once, at the SE edge.
- `SEContext::init` calls `s->venue_id()` before the `s != nullptr` check.
- State is keyed by venue only — mids of different symbols mix into one rolling buffer. Key by (symbol, venue): intern symbol once at `on_book_update` entry via `SymbolTable::lookup`, drop `INVALID_SYMBOL_ID`, index flat arrays by id.
- Freshness: checking the *current* update's age is ~always fresh (synchronous call). The useful check is the *other* venue's last-update age (cross-venue staleness).

## 2. FeedHandler
- Populate the new `BookUpdate` flow fields (`last_trade_price/qty`, `aggressor_side`) from OrderExecuted events; zero qty for add/cancel updates.
- Stamp `recv_ns` with `hft::now()` (steady clock).
- Replace `depth_price`/`depth_qty` top-of-book stubs with a real depth walk.

## 3. SEContext metrics (compute once per update; strategies only read)
Per (symbol, venue):
- **mid** — store `bid + ask` (double-ticks) to avoid losing the half-tick.
- **fast MA / slow MA** of mid (~5 / ~20 updates) — momentum detection.
- **rolling stddev** of mid (RollingBuffer has it) — mean-reversion z-score.
- **top-N depth imbalance** — `bid_vol / (bid_vol + ask_vol)` over top 3 levels via `IVenueState::depth_qty`.
- **signed aggressive flow** — rolling sum of buy-initiated minus sell-initiated `last_trade_qty`. The decoy-killer; shared by all three strategies.
- **persistence counter** — consecutive updates a condition (e.g. imbalance > 0.70) has held.

Gate everything on warm-up (`RollingBuffer::full()`) and on venue activity.

## 4. Strategies (thin: read ctx, threshold, own state machine)
Each one: `Idle → Signaled → InPosition → Exiting`, cooldown after exit. Without fills (blocked on IExecutionListener) cap to one open position per symbol.

- **Mean reversion (REV):** fire when |mid − mean| > X ticks (or > Y·stddev). Confirm spike is *thin*: signed flow ≈ 0 after the jump. Sustained flow = momentum, veto. Fade; exit at mean or timeout.
- **Momentum (MOM):** fast MA crosses above slow MA (or N higher mids). Confirm: signed flow positive and sustained. Enter with trend; exit on re-cross or no new high for M updates.
- **Imbalance (ABC):** imbalance > 0.70 persisting K updates **and** bids still resting (defeats the cancel decoy); stronger confirm = first aggressive buy print. Buy at ask; exit after the sweep or when imbalance collapses.

## 5. Later / blocked
- Fills, inventory, P&L → needs Group 5's `IExecutionListener`.
- Raise at freeze: `IMatchingEngine` single `out_exec` can't express a multi-level sweep; `IRiskGateway` unsized `char*` reason buffer.
