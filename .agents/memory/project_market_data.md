---
name: project-market-data
description: "FeedHandler→StrategyEngine market data pattern: push enriched event + read-only book reference"
metadata: 
  node_type: memory
  type: project
  originSessionId: 3ac056e3-4f68-4073-86c8-bb9908a1527e
---

Pattern chosen: **push enriched event (1) + read-only book reference (2)**.

**Why:** Single-threaded system (one UDP recv loop). No lock needed. Strategy reads book inside callback — same call stack, no race. Request/response would require second thread + buffer, complicating FeedHandler unnecessarily.

**How to apply:**
- Extend `BboUpdate` with `venue_id`, `is_stale`, `recv_ns`
- Push via existing `on_bbo_update` callback
- Expose `const LimitOrderBook* get_book(Symbol) const` on FeedHandler
- StrategyEngine holds `const FeedHandler&` reference, pulls depth only when BBO signal warrants it

**Related:** [[project-arch]]
