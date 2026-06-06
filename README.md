# Trading Systems in C++

Implement subsystems: matching engines, gateways, publishers, feed handlers, risk validation, and order routers, split between the Exchange Cage and the Trading Firm Cage.

**Scope:** You are building a complete, working, end-to-end simulated trading loop. Getting the loop correct is the assignment. Making it fast is a second phase you move into after correctness — and it is largely optional and exploratory (see §3 and §6). Do not start optimizing before your subsystems are working well.

## 0. Design Philosophy — Read This First

### Modularity vs. speed: a deliberate trade-off

This system is wired together through shared virtual interfaces (`IMatchingEngine`, `IMarketDataSink`, `ISmartOrderRouter`, `IRiskGateway`, `IVenueClient`). Every subsystem talks to its neighbours through an abstract base class with virtual methods.

You should know: **this is not how a production HFT hot path is built.** A virtual call goes through a vtable — an indirect jump the compiler usually cannot inline, which can cost a branch misprediction, adds instruction-cache pressure, and blocks whole-program optimization across the call boundary. In a real low-latency engine, those nanoseconds matter, so production code removes runtime polymorphism from the hot path using techniques like CRTP (static polymorphism), templates, `std::variant` + `std::visit`, or tag dispatch. The fastest engines are often a single monomorphic template instantiation with no virtual calls anywhere on the critical path.

We are choosing modularity anyway, on purpose, at least for the start until all the subsystems are running. Here is the reasoning:

- **Parallel development.** Five groups can build against a contract simultaneously. Group 2 doesn't need Group 1's matching engine to exist in order to write and test their own subsystem — they code to the interface and use a stub.
- **Swappable implementations.** The same `IVenueClient` interface lets you plug in the real exchange gateway, a mock, the PCAP replayer, or the synthetic simulator without touching the strategy. This is enormously valuable for testing and is the backbone of the ScenarioRunner.
- **Clear boundaries and teachability.** Interfaces make the system legible. You can reason about one subsystem at a time, and an examiner can read your code and immediately see the seams.
- **The cost is measurable and contained.** Because the seams are explicit, you can later measure exactly what one of them costs and decide, with data, whether to remove it.

The rule that follows from this: **optimize within the boundaries, not by tearing them out.** Your fast object pool, your cache-friendly book layout, your lock-free queue — all of that lives behind an interface. The interface stays. Only once all the subsystems are running, in §6 would you explore taking one or more hot interfaces, replacing it with CRTP/templates in a branch, measuring the latency difference, and writing up what you found. That measurement is the lesson; the production answer ("remove the virtual call") only means something once you've quantified what it buys.

## 1. Subsystem Architecture & Boundary Interfaces

The system consists of 7 core subsystems split across two network cages. In the real world, an exchange runs its matching engine inside a data centre, and trading firms rent rack space — a "cage" — in the same building to sit physically close to the matching engine. That arrangement is called **colocation**, and the two-cage split models it.

### Component Topology & Message Flow

```
+-------------------------------------------------------------------------------------+
|                                   EXCHANGE CAGE                                     |
|                                                                                     |
|  +---------------------+       +---------------------+       +------------------+    |
|  | Order Entry Gateway | ----> |   Matching Engine   | ----> | MD Publisher     |    |
|  | (OUCH TCP server)   | <---- | (price-time match)  |       | (ITCH multicast) |    |
|  +---------------------+       +---------------------+       +------------------+    |
|     ^   |  exec reports                                            |                 |
+------|--|----------------------------------------------------------|----------------+
       |  |                                                          |
  OUCH |  | exec reports (OUCH 'A'/'E'/'C')           ITCH 5.0 over   | UDP multicast
 (TCP) |  v   back to firm                            MoldUDP-lite    v
+------|----------------------------------------------------------------|---------------+
|      |                          TRADING FIRM CAGE                     |               |
|  +---------------------+       +---------------------+       +------------------+     |
|  |    Risk Gateway -   | <---- | Smart Order Router  |       |  Feed Handler    |     |
|  | (pre-trade checks)  | ----> |    (SOR engine)     |       | (L3 order book)  |     |
|  +---------------------+ fills +---------------------+       +------------------+     |
|         |  ^                          ^   |  fills                  |  BBO            |
|  OUCH   |  | exec reports             |   | child-order status      v  updates        |
|  out    |  |                          |   v                  +-------------------+    |
|         |  +-----<------<------<-------+-------<------<-------| Strategy Engine  |    |
|         +-->-- (one IVenueClient per venue) -->--             | (signal + state) |    |
|                                                               +------------------+    |
|                                                                                       |
|   Routing fan-out: SOR --> IVenueClient[venue A] --> Risk --> OUCH --> Exchange A     |
|                    SOR --> IVenueClient[venue B] --> Risk --> OUCH --> Exchange B     |
+---------------------------------------------------------------------------------------+
```

Two things this diagram fixes versus the old draft:

1. **Execution reports flow back into the firm.** Fills and acks (OUCH OrderAccepted `'A'`, Executed `'E'`, Canceled `'C'`) return from the exchange, through the venue client, and are delivered to the SOR (child-order status), the Risk Gateway (position/limit updates), and the Strategy (inventory and P&L). A stateful strategy cannot work without this loop, so it is now a required interface, not an afterthought.
2. **The SOR routes to more than one venue.** The simulator provides two or three mock venues (see §7). Routing across venues is the SOR's reason to exist, so a single-venue topology would make the component degenerate.

### The Routing Ownership Chain (resolve this before you code)

The order of hops on the way out is fixed and must be agreed by all groups:

```
Strategy --route_order()--> SOR --send()--> IVenueClient --> Risk Gateway --> OUCH wire --> Order Entry Gateway
```

- The **SOR** owns slicing a parent order into child orders and choosing which venue each child goes to.
- Each **IVenueClient** implementation wraps exactly one venue's path: it runs the child order through the Risk Gateway (risk is the last check before the wire, as in real systems) and then serializes OUCH onto the socket.
- **Execution reports** travel the reverse path and are fanned back out via a callback interface (`IExecutionListener`, provided by Group 5) so SOR, Risk, and Strategy each receive them.

### The 7 Subsystems

#### 1. Feed Handler — Trading Firm Cage

- **What it is:** an ultra-low-latency binary market-data receiver and book builder.
- **Core tasks (required):** consume UDP multicast packets, parse big-endian ITCH 5.0, reconstruct the L3 (full order-by-order) limit order book, and publish BBO changes.
- **Sequence handling (required, simplified):** each packet carries a monotonic sequence number (a lightweight stand-in for the real MoldUDP64 layer). The feed handler must detect gaps (missed sequence numbers) and, at minimum, log them and flag the book as stale. *Stretch:* request a retransmit / replay a snapshot to recover (see §6).
- **Dependency on subsystem 7:** the sequence number is stamped by the Market Data Publisher (subsystem 7, §1). Groups 1 and 4 must agree the wire location of this field (in `MessageHeader` or in a thin outer frame) with Group 5 before the interface freeze.
- **Interfaces:** In — UDP multicast socket. Out — `IMarketDataSink::on_bbo_update`.

> **Note:** real ITCH multicast runs over MoldUDP64 and real OUCH runs over SoupBinTCP — session layers that handle sequencing, heartbeats, login, and recovery. We replace those with a single sequence number on the wire. Detecting a gap is the one piece of that machinery we keep, because it is the feed handler's most important real-world job.

#### 2. Strategy Engine — Trading Firm Cage

- **What it is:** the trading-logic coordinator and the holder of firm-side state (inventory, working orders, P&L).
- **Core tasks (required):** consume BBO changes, consume execution reports (fills/acks), and generate parent buy/sell orders from a target signal.
- **Interfaces:** In — implements `IMarketDataSink` and `IExecutionListener`. Out — `ISmartOrderRouter::route_order`.
- **Ownership note:** see §2 for who writes which strategy. Each strategy plugs into the shared harness via the same interfaces.

#### 3. Smart Order Router (SOR) — Trading Firm Cage

- **What it is:** the order-execution optimizer.
- **Core tasks (required, trimmed):** slice a parent order into child orders; choose a venue for each child from the available venues; choose passive vs. aggressive placement; track child-order status from execution reports; compute basic execution metrics (fill rate, slippage vs. arrival price).
- **Advanced behaviour (§6 stretch):** TWAP/VWAP scheduling, queue-position modelling, internalization/crossing, fee/rebate-aware venue selection. 
- **Interfaces:** In — implements `ISmartOrderRouter`, listens on `IExecutionListener`. Out — one `IVenueClient` per venue.

#### 4. Risk Gateway — Trading Firm Cage

- **What it is:** the outbound pre-trade risk filter — the last check before an order hits the wire.
- **Core tasks (required):** validate each child order against max order size, price collars, and message-rate thresholds; reject violations. These map to the real-world "market access" controls firms are required to run.
- **Interfaces:** In — implements `IRiskGateway`, called by each `IVenueClient`; also consumes execution reports to keep running position state. Out — passes approved orders to the OUCH serializer; emits OUCH EnterOrderMessage `'O'` over TCP.
- **Stretch (§6):** position limits, max notional, a global kill-switch, duplicate-order detection, self-trade prevention.

#### 5. Order Entry Gateway — Exchange Cage

- **What it is:** the inbound exchange gateway.
- **Core tasks (required):** accept TCP client connections, deserialize OUCH EnterOrderMessage packets, forward to the matching engine, and write execution reports (`'A'`/`'E'`/`'C'`) back to the client socket.
- **Interfaces:** In — TCP server for OUCH. Out — `IMatchingEngine::process_order`; writes OUCH exec reports back to the socket.

#### 6. Matching Engine — Exchange Cage

- **What it is:** the source-of-truth transaction book.
- **Core tasks (required):** maintain the authoritative L3 order book, match crossed orders by price-time priority, generate match/exec events, and return confirmations synchronously to the gateway while pushing match notifications to the publisher.
- **Interfaces:** In — implements `IMatchingEngine`. Out — exec confirmations to the Order Entry Gateway; match events to the MD Publisher.
- **Stretch (§6):** additional order types (IOC, FOK, post-only, market), hidden/iceberg orders, self-trade prevention, pro-rata matching as an alternative priority model.

#### 7. Market Data Publisher — Exchange Cage

- **What it is:** the outbound exchange feed broadcaster.
- **Core tasks (required):** map match events into big-endian ITCH 5.0 packets, stamp each with a monotonic sequence number, and broadcast over UDP multicast.
- **Sequence number (required):** every published packet must carry a monotonic, contiguous sequence number so that the Feed Handler (subsystem 1, §1) can detect gaps. The sequence number must increment by exactly 1 per packet, across both `AddOrder` and `OrderExecuted` message types, forming a single stream. Groups 4 and 1 must agree the wire location of this field with Group 5 before the interface freeze (see §7).
- **Interfaces:** In — internal listener on match outcomes. Out — UDP multicast socket.

#### Signal Generator — Simulator component (Groups 3 & 4)

- **What it is:** a programmatic ITCH 5.0 market-data stream generator that embeds the four signal patterns defined in §Signal Event Designs below. Unlike `scenario_player` (which replays a static JSON file), the Signal Generator constructs each signal's mechanics in C++ — the students must understand *why* each event sequence creates a detectable signal.
- **Why it exists:** Groups 1 and 2's strategy engines need realistic, repeatable ITCH streams to detect signals against. The Signal Generator is what puts those signals on the wire.
- **Core tasks (required):** implement the four `inject_*` functions in `simulator/signal_generator.cpp`. The file structure, CLI, baseline-book helpers, `VenueStream`, and `noise_tick` infrastructure are provided. You fill in the bodies:

  | Function | Signal | Key mechanics |
  |---|---|---|
  | `inject_imbalance` | Order-book imbalance | Add heavy bid orders → hold `gap_ms` → sweep the offer |
  | `inject_xvenue` | Cross-venue latency arb | Reprice Venue A immediately; delay Venue B by `gap_ms` |
  | `inject_momentum` | Momentum | Periodic aggressive buys, one tick per step, ~10 steps |
  | `inject_mean_reversion` | Mean reversion | One large spike sweep; refill ask liquidity after `gap_ms` |

- **Also required — decoy variants:** each function receives a `decoy` flag. When set, plant the surface pattern but do not follow through (see §Signal Event Designs for the decoy rules for each signal). The strategy must distinguish real signals from decoys.
- **Difficulty knob:** `--gap-ms N` shrinks or widens the latency window. Your implementation must respect this parameter precisely so the instructor can tighten the gap as the cohort improves.
- **Interfaces:** Out — ITCH 5.0 UDP datagrams on the configured address/port (identical wire format to `scenario_player` and `feed_publisher`). No `common/` virtual interfaces — this is a pure simulator tool.

> See §Signal Event Designs for the full event timelines, the decoy definitions, and the table of difficulty-tuning knobs.

## 2. Team Assignments

Twelve students, with the workload evened out so that the two-person groups are not carrying the widest scope.

| Group | Members | Subsystems |
|---|---|---|
| **Group 5 — Orchestrator** | Hari & Sushil | Project Management, Common infrastructure, shared types & interfaces, the `IExecutionListener` plumbing, + Strategy Engine implementation, and the ScenarioRunner integration harness, multiple exchange venues, multiple trading firms, TUIs |
| **Group 1** | Sushant, Arivoli, Jithin | Feed Handler + their own Strategy implementation |
| **Group 2** | Anurag, Bhavay, Sumanyu | Matching Engine + their own Strategy implementation |
| **Group 3** | Siddharth & Ashwin | Order Entry Gateway + Smart Order Router (SOR) + Signal Generator (with Group 4) |
| **Group 4** | Akshat & Abhijai | Market Data Publisher + Risk Gateway
+ Signal Generator (with Group 3) |

## 3. Development Mandates

### Required

- **Correctness.** Your subsystem produces the right outputs for the golden-test scenarios.
- **Interface compliance.** You implement the shared interfaces exactly as published by Group 5, with no signature drift.
- **Type safety.** Use the shared domain types in `common/include/hft/` (`Price`, `Quantity`, `Symbol`, …) instead of raw primitives.

### Recommended / Optional (the performance track — explore after correctness)

Get the basics right first; then pick from §6. None of them is required to pass.

- Low latency on the trading and execution paths.
- Zero (or low) allocation on the hot path after startup — no `new`/`malloc`/container reallocation inside hot loops.
- Thread pinning of critical threads to physical cores via `hft/thread_utils.hpp`.

> **Platform caveat for thread pinning.** Hard CPU affinity works on Linux (`sched_setaffinity`). On macOS — especially Apple Silicon — affinity is at best a hint and effectively a no-op, so you can write the code but you can only verify pinning on Linux. Develop the perf track on Linux if you can.

## 4. Goals & Quality Bar

There is no formal grading. The goal is a complete, working, end-to-end trading loop. Use these dimensions as a self-assessment:

| Dimension | What good looks like |
|---|---|
| **Correctness** | All golden-test scenarios pass; edge-case behaviour matches the spec |
| **Interface compliance** | Exact signature match to frozen interfaces; no unilateral drift |
| **Test quality** | Behaviour tests are meaningful, run in CI, and fail informatively on a stub |
| **Performance track** | Latency distribution reported; at least one measured optimisation from §6 |

## 5. Testing

- **Prove "zero allocation" instead of assuming it.** Override the global `operator new` so it increments a counter (or `abort()`s) and assert that the count does not change across a hot-loop scenario. This turns the allocation mandate from an honour system into a passing/failing test.
- **Report latency as a distribution, not a single number.** Use `rdtscp` or `std::chrono::steady_clock`, collect samples, and report p50 / p99 / p99.9. Tail latency is what matters in HFT; a good mean with a bad p99 is a bad system. An HdrHistogram-style structure is ideal.
- **Measure before and after every optimization.** If you can't show the delta, you don't know whether the change helped.

## 6. Going Further — Explorations Once the Basics Work

Pick from these after your subsystem passes its golden tests. They are graded as bonus/depth, not as pass/fail. Each one is a chance to **measure**, not just to implement.

### 6.1 The headline exploration: measure the cost of an interface

Take a hot-path virtual interface (e.g. `IMarketDataSink::on_bbo_update`) and create a branch that replaces it with CRTP / static polymorphism so the call inlines. Benchmark both with the §5 methodology and discuss the latency delta and the assembly difference (use Compiler Explorer / godbolt). This is linked to the §0 discussion: now you know what the modularity cost is.

### 6.2 Memory & allocation

- Pre-allocated object pools and free-lists for orders and book nodes.
- Arena / bump allocators for transient per-message work.
- Intrusive data structures (nodes carry their own list/tree hooks) instead of `std::list`/`std::map`.
- Struct-of-Arrays (SoA) vs Array-of-Structs for the book, for cache density.
- Replace `std::map<Price, …>` with a price-level array indexed by ticks from a reference price for O(1) BBO access; a bitmap of occupied levels + find-first-set finds the best price.
- Object recycling instead of construct/destruct churn.

### 6.3 Cache & data layout

- `alignas(64)` to cache-line-align hot structures; separate hot and cold fields to avoid dragging cold data into cache.
- Eliminate false sharing between threads with padding.
- Software prefetch (`__builtin_prefetch`) ahead of predictable accesses.
- Minimize pointer chasing; keep the working set in L1/L2.

### 6.4 Dispatch & branch behaviour

- `std::variant` + `std::visit`, or hand-rolled tagged unions, for message handling without virtual calls.
- `[[likely]]`/`[[unlikely]]` hints; branchless formulations of hot conditionals.
- Avoid exceptions on the hot path — return `std::expected` / error codes.
- Push work to compile time with `constexpr` and template specialization per message type.

### 6.5 Concurrency

- Lock-free SPSC ring buffers between subsystems (the LMAX Disruptor pattern is worth reading about).
- The single-writer principle; seqlocks for cheap reader access to slowly-changing state.
- Busy-poll / spin instead of condition variables to cut wake-up latency (you trade CPU for latency — discuss the trade).
- Careful `std::atomic` memory ordering (use relaxed/acquire/release deliberately, not `seq_cst` everywhere).
- On Linux: core isolation (`isolcpus`), interrupt affinity, disabling hyperthreading on hot cores.

### 6.6 Networking

- Batch packet reads (`recvmmsg`); parse in place (zero-copy) rather than copying into buffers.
- `SO_BUSY_POLL` / busy-polling sockets.
- Kernel bypass (DPDK, Solarflare ef_vi, or io_uring) — powerful but hardware-dependent; describe what it would buy you even if you can't run it.
- NIC tuning: interrupt coalescing, RSS, IRQ affinity.

### 6.7 Compiler & build

- `-O3`, `-march=native`, LTO, and profile-guided optimization (PGO).
- Judicious `always_inline`; inspect generated assembly to confirm the compiler did what you think.
- Microbenchmarks (e.g. Google Benchmark) — but remember they often miss real cache effects, so trust the end-to-end numbers too.

### 6.8 Profiling & methodology

- `perf` / `perf stat` for cache-miss and branch-miss counters; flame graphs for hot spots.
- Always A/B each change against the §5 latency distribution.

### 6.9 Functional depth (not just speed)

- **Matching Engine:** IOC/FOK/post-only/market orders; hidden & iceberg orders; self-trade prevention; pro-rata matching as an alternative to price-time.
- **Risk Gateway:** position & notional limits; a global kill-switch; duplicate-order and self-trade checks.
- **Feed Handler:** real gap recovery — retransmission requests, or a Glimpse-style snapshot rebuild after a gap.
- **SOR:** TWAP/VWAP scheduling; queue-position estimation; fee/rebate-aware venue selection; internalization/crossing.
- **Strategy:** a simple market maker with inventory skew, or a cross-venue signal that exploits price differences between the mock venues.
- **Protocol realism:** reintroduce a minimal SoupBinTCP-style session layer (login, heartbeats, sequenced messages) on the OUCH path, or a MoldUDP64-style framing layer on the ITCH path.

## 7. Submission & Milestones

### Interface freeze

The shared interfaces in `common/include/hft/interfaces/` must be **agreed and frozen by all groups together** before parallel development begins. Once frozen, no group may change a virtual method signature unilaterally — all proposed changes must go through Group 5 (Orchestrator) and be agreed by all affected groups.

The rationale: five groups build in parallel against these contracts. A unilateral signature change after the freeze breaks every other group's build and is worse than not making the change at all.

> **All groups:** agree the freeze point in your first session together and record the date in your team's shared notes.

### What to submit

Each group submits a pull request against `main` that includes:

1. Their subsystem implementation files (see §2 for ownership).
2. Behaviour tests in `tests/unit/` or `tests/integration/` that cover the required behaviour listed in §1.
3. A brief write-up in their subsystem directory describing design choices, any stretch work completed, and (if applicable) latency measurements from §5.

---

## 8. Usage of AI Policy

Prompting LLMs such as Claude is permitted for low-level programming questions or high-level conceptual questions about language models, but using it directly to solve the problem is prohibited. The base-repo scaffolding (interfaces, stubs, skeleton tests) is provided and is fair to build on.

The policy is **two-tier**, split by directory: 

* The provided infrastructure in `common/` (domain types, the ITCH/OUCH codec, networking and sequence helpers, containers) is trusted, given to you, and not graded — read it and use AI freely to understand and modify it. 

* Your subsystem work under `exchange/` and `trading_firm/` is **AI-free**, with a short allowlist of non-assessed mechanical exceptions (build wiring, test code, CLI/config parsing, logging, TUI, perf measurement). The same AI-free rule extends to the four `inject_*` function bodies in `simulator/signal_generator.cpp` (Groups 3 & 4's Signal Generator) — they are graded student work even though the file lives under `simulator/`; the rest of `simulator/` is provided scaffolding.

For the operative rules — the full allowlist and what AI may assist with as a teaching aid — see **`AGENTS.md`** in the root of the repository.

This Usage of AI Policy is adapted from Stanford's CS336 course.

## 9. Project Structure

```
common/         Shared headers: types, protocols (ITCH 5.0, OUCH 4.2), interfaces,
                IExecutionListener, sequence/framing helpers
exchange/       Exchange Cage subsystems (Matching Engine, Order Entry Gateway, MD Publisher)
trading_firm/   Trading Firm Cage subsystems (Feed Handler, Risk Gateway, SOR, Strategy)
simulator/      Exchange simulators (feed publisher, OUCH server x2-3 venues, PCAP exchange)
scenarios/      JSON scenario files for deterministic replay
tests/          Unit, integration, and golden-output test suites
demo/           End-to-end demo scripts and web dashboard
```

---

# Signal Event Designs — HFT Strategy Scenarios

Concrete, replayable event sequences for the three signals the Strategy module will discover:

1. **Order-book imbalance** (microstructure)
2. **Cross-venue latency arbitrage** (cross-venue — uses your 2–3 mock venues)
3. **Momentum & mean reversion** (statistical — a paired set of foils)

All three live entirely in the market-data feed you already produce. No news/event feed is required.

## 0. The universal pattern (read first)

Every scenario follows the same shape, because that shape is what makes a signal teachable:

```
  baseline churn  →  [ SIGNAL planted ]  →  ( latency gap )  →  predicted price move
                          ^                       ^                     ^
                   detectable rule         the prize: fast            the payoff a correct
                                           strategy acts here         strategy captures
```

- **The gap is the difficulty knob.** A wide gap rewards even a slow strategy; a narrow gap rewards only a fast, well-optimized one. Shrink it as the cohort improves.
- **A decoy variant** of each scenario plants the same surface pattern but with no follow-through, so a naive detector that fires on the pattern alone loses money. Robust detection requires a confirming condition.

> **A note on time units.** Real latency arbitrage plays out in microseconds. The timelines below use milliseconds so the gaps are observable and measurable on student laptops (no kernel-bypass NICs). Treat the absolute numbers as a teaching scale you can compress toward µs later — the relative structure is what matters.

### At a glance

| Scenario | Family | Detection rule (short) | Correct action | Confirming condition (defeats decoy) |
|---|---|---|---|---|
| Imbalance | Microstructure | Top-N bid/ask volume ratio > threshold, persists K updates | Buy ahead of the lift | Aggressive flow confirms; imbalance doesn't just cancel |
| Cross-venue arb | Cross-venue | Lead venue bid > lag venue ask (dislocation) | Buy the lagging venue | Dislocation persists > a few updates, real size |
| Momentum | Statistical | Fast MA crosses above slow MA / N higher mids | Buy with the trend | Move is backed by sustained one-sided flow |
| Mean reversion | Statistical | Mid deviates > X ticks from rolling mean | Fade the spike | Spike is thin/one-off, no follow-on flow |

## 1. Order-book imbalance

**Instrument:** ABC, tick = 0.01. Baseline BBO = 100.01 bid / 100.02 ask.

**Baseline book (steady state):**

| Side | Price | Qty |
|---|---|---|
| Ask | 100.04 | 10 |
| Ask | 100.03 | 10 |
| Ask | 100.02 | 10 |
| Bid | 100.01 | 10 |
| Bid | 100.00 | 10 |
| Bid | 99.99 | 10 |

Top-3 imbalance ≈ 0.50 (30 bid vs 30 ask). Small random adds/cancels keep it near 0.50 during t = 0–200 ms.

**Signal timeline:**

| t (ms) | Event | Resulting state |
|---|---|---|
| 200 | AddOrder bid 100.01 ×50; AddOrder bid 100.00 ×40 | Bid top-3 ≈ 110 vs ask 30 → imbalance ≈ 0.79 (fires) |
| 200–245 | (book holds) | Latency gap — correct strategy buys at 100.02 here |
| 250 | Aggressive buys sweep 100.02 ×10 and 100.03 ×10 | BBO moves to 100.04 / 100.05, mid +3 ticks |

**Detection rule:** compute `bid_vol / (bid_vol + ask_vol)` over the top N levels; signal if it exceeds, say, 0.70 for K consecutive updates.

**Payoff:** buying ~100.02 in the gap and exiting after the move ≈ +2–3 ticks.

**Decoy variant (`imbalance_fakeout_ABC`):** plant the same large bids at t = 200, then cancel them at t = 230 with no price move. Imbalance spikes then collapses. A detector that fired on the spike alone is now long with nothing behind it. *Robust fix:* require imbalance to persist K updates and be confirmed by aggressive buy flow before acting.

## 2. Cross-venue latency arbitrage

**Instrument:** XYZ on Venue A (lead) and Venue B (lag), tick = 0.01. Both start 50.00 / 50.01.

**Signal timeline:**

| t (ms) | Venue A | Venue B | State |
|---|---|---|---|
| 0 | Informed buy lifts A; A reprices to 50.04 / 50.05 | still 50.00 / 50.01 (stale) | A_bid 50.04 > B_ask 50.01 → dislocation (fires) |
| 0–30 | 50.04 / 50.05 | 50.00 / 50.01 | Latency gap — buy B at 50.01 here |
| 30 | 50.04 / 50.05 | catches up to 50.04 / 50.05 | dislocation closes |

**Detection rule:** read both feeds; signal when `lead.bid > lag.ask` (a locked/crossed cross-venue state), persisting more than a couple of updates and on non-trivial size.

**Payoff:** buy B at 50.01, worth ~50.04 after it catches up ≈ +3 ticks (minus fees; model maker/taker if you want to teach fee-aware routing later).

**Decoy variant (`xvenue_noise_XYZ`):** (a) A moves on a tiny one-lot print then snaps back — no real information, B shouldn't follow; or (b) A and B both reprice within 1 ms — no exploitable gap. Teaches the strategy to require a persistent, real-size dislocation rather than chasing noise.

**Difficulty knob:** compress the 30 ms gap toward sub-millisecond. As it shrinks, only teams whose feed handler and strategy are genuinely optimized can still capture it — this is where the §6 performance work in the spec starts to pay off.

## 3a. Momentum

**Instrument:** MOM, tick = 0.01. Start 100.00 / 100.01.

**Signal timeline:** a steady uptrend backed by sustained, one-sided aggressive buying — this backing is the whole point.

| t (ms) | Event | Mid |
|---|---|---|
| 0 | baseline | 100.005 |
| 20, 40, 60 … 200 | every ~20 ms, buyer-initiated trades lift the offer one tick; each step has real buy volume | rises 1 tick/step → 100.105 by t=200 (+10 ticks) |
| > 200 | trend flattens | holds near 100.10 |

**Detection rule:** fast MA (e.g. 5-update) crosses above slow MA (e.g. 20-update), or N consecutive higher mids.

**Action & payoff:** buy after the cross (≈ t = 60, mid ~100.03); the trend continues to 100.105 ≈ +7 ticks captured. The continuation persisting is what makes this momentum rather than a spike.

## 3b. Mean reversion

**Instrument:** REV, tick = 0.01. Oscillates tightly around a mean of 100.00 (±1 tick), low volatility.

**Signal timeline:** a sharp, thin, one-off dislocation with no follow-on flow.

| t (ms) | Event | Mid |
|---|---|---|
| 0–100 | baseline oscillation around 100.00 | ~100.00 |
| 100 | a single large aggressive buy (or a brief ask-side vacuum) jolts the mid | 100.10 (+10 ticks), one step |
| 100–150 | liquidity refills; aggressor is done; no further buying | reverts to ~100.01 |

**Detection rule:** mid deviates more than X ticks (or > Y standard deviations of the rolling window) from the rolling mean → expect reversion.

**Action & payoff:** fade it — sell ~100.10, cover ~100.01 ≈ +8–9 ticks captured.

## 4. Why run both: the foil (the core lesson)

Scenarios 3a and 3b present the **identical surface pattern** — "the mid just jumped up several ticks." Yet the correct response is opposite: chase in momentum, fade in mean reversion. A student who codes one naive price-only rule will be right half the time and whipsawed the other half.

The distinguishing feature is **order-flow backing**:

- Momentum moves ride sustained, one-sided aggressive flow (informed) → continuation.
- Mean-reversion spikes are thin, one-off liquidity events (uninformed) → reversion.

So the robust strategy must combine price-path detection with flow confirmation — which is exactly the machinery from Signal 1 (imbalance/flow). That's the elegant payoff of this trio: the three signals reinforce each other instead of being three disconnected rules. A strong submission will share a flow-measurement component across all three.

## 5. Difficulty-tuning knobs

| Knob | Easier | Harder |
|---|---|---|
| Latency gap | wide (50+ ms) | narrow (→ sub-ms) |
| Detection threshold margin | signal far past threshold | signal hovers near threshold |
| Decoy frequency | rare | frequent, interleaved with real signals |
| Flow ambiguity (3a vs 3b) | clearly backed / clearly thin | borderline cases needing judgment |
| Noise floor | quiet baseline | heavy baseline churn masking the signal |
| Move size | large (many ticks) | small (1–2 ticks, near transaction cost) |

## 6. Illustrative scenario-file shape

Adapt to your actual `scenarios/` JSON schema — this just shows the structure:

```json
{
  "scenario": "imbalance_up_ABC",
  "symbol": "ABC",
  "tick_size": 0.01,
  "baseline_book": {
    "asks": [[100.02,10],[100.03,10],[100.04,10]],
    "bids": [[100.01,10],[100.00,10],[99.99,10]]
  },
  "events": [
    {"t_ms": 200, "type": "add_order",  "side": "B", "price": 100.01, "qty": 50},
    {"t_ms": 200, "type": "add_order",  "side": "B", "price": 100.00, "qty": 40},
    {"t_ms": 250, "type": "aggressive", "side": "B", "qty": 20}
  ],
  "expected_signal": {"direction": "up", "detect_by_ms": 245},
  "scoring": {"entry_ref": 100.02, "target": 100.04}
}
```

The `expected_signal` and `scoring` blocks let the ScenarioRunner grade both whether the strategy detected the signal in time **and** whether it captured the move — independent of any single strategy's style.

## 7. How these map to your ITCH events and simulators

- **Single-venue scenarios** (imbalance, momentum, mean reversion) are sequences of ITCH AddOrder (`'A'`), OrderExecuted (`'E'`), and OrderCancel/Delete (`'X'`/`'D'`) messages emitted by `simulator/feed_publisher`. The "aggressive" events resolve into executions that move the BBO.
- **Cross-venue arbitrage** uses two `feed_publisher` / `ouch_exchange` instances (Venue A and Venue B) replaying the same symbol with deliberately staggered timestamps — the stagger is the signal.
- Each scenario should ship in both the **simulated-clock mode** (for deterministic golden tests) and a **live-socket mode** (for the real timing/latency experience). Grade detection-and-capture on the deterministic mode so results are reproducible.
