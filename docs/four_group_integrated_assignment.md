# HFT Bootcamp: Four-Group Integrated Assignment Plan

This document reframes the existing three HFT subsystem projects into one integrated
four-group software project. The goal is to make the bootcamp feel like a real
large-scale C++ codebase: students join an existing, incomplete trading platform,
complete their assigned subsystem, respect shared interfaces, and integrate with
other teams through explicit contracts.

The assignment should not begin from an empty repository. Students should receive a
partially built C++20 monorepo containing shared types, interfaces, protocol
definitions, skeletal data structures, TODO implementations, and tests that encode
the expected behavior.

The intended teaching outcome is twofold:

1. Students practice modern C++ features in realistic places: concepts, templates,
   RAII, smart pointers, ranges, `std::execution`, `std::span`, `std::variant`,
   atomics, and cache-conscious containers.
2. Students experience large-scale software development: subsystem ownership,
   stable contracts, integration tests, observability, deterministic scenarios,
   and working with code they did not design from scratch.

---

## 1. Project Overview

The four groups collectively build a miniature trading platform:

```text
Exchange Simulator
   |
   | ITCH-like UDP market data
   v
Group 1: Feed Handler / Book Builder
   |
   | Normalized BBO and book updates
   v
Group 4: Integration / Strategy / Scenario Harness
   |
   | Parent orders
   v
Group 3: Smart Order Router
   |
   | Child orders
   v
Group 2: Pre-Trade Risk Gateway
   |
   | Accepted OUCH-like orders
   v
Exchange Simulator
```

The first three groups own performance-critical trading subsystems. The fourth
group, assigned to the strongest students, owns the integrative platform work:
contracts, simulator, deterministic scenarios, metrics, orchestration, and the
final end-to-end demo.

Group 4 should not become a general support team for unfinished work. It should
own a concrete subsystem: the exchange simulator and integration harness.

---

## 2. Group Responsibilities

### Group 1: Feed Handler / Book Builder

Owns inbound market data processing.

Responsibilities:

* Consume ITCH-like UDP packets from the simulator.
* Decode binary market data messages using shared protocol structs.
* Maintain per-symbol order book state.
* Publish normalized BBO and book updates to downstream consumers.
* Preserve the no-allocation hot path after startup.
* Benchmark parser-to-book latency and messages processed per second.

Key C++ features:

* `std::span` for zero-copy packet parsing.
* `std::variant` for normalized market events.
* templates for side-specific order book behavior.
* `std::vector`, fixed-capacity containers, and cache-friendly layout.
* RAII socket wrappers and thread pinning guards.

Suggested classes:

```cpp
class ItchParser;
class BookBuilder;
class BboPublisher;

template <typename BookStorage>
class FeedHandler;
```

---

### Group 2: Pre-Trade Risk Gateway

Owns order validation before orders are sent to the simulated exchange.

Responsibilities:

* Accept OUCH-like order requests over TCP or an internal test transport.
* Decode order-entry messages using shared protocol structs.
* Implement price-collar, max-size, and rate-limit checks.
* Return explicit accept/reject verdicts.
* Compare runtime polymorphic risk rules with compile-time template rules.
* Benchmark risk evaluation latency per order.

Key C++ features:

* smart pointers for runtime rule ownership.
* virtual interfaces for runtime polymorphism.
* concepts and variadic templates for static risk composition.
* atomics or fixed-window state for rate limiting.
* RAII socket/session ownership.

Suggested classes:

```cpp
class IRiskRule;
class PriceCollarRule;
class MaxOrderSizeRule;
class RateLimitRule;
class RuntimeRiskEngine;

template <RiskRule... Rules>
class StaticRiskEngine;
```

---

### Group 3: Smart Order Router

Owns routing parent orders into child orders across venues.

Responsibilities:

* Receive parent orders from the integration strategy.
* Consume venue book snapshots or BBO updates.
* Split parent orders into child orders.
* Implement volume-weighted and latency-weighted routing.
* Dispatch child orders concurrently.
* Measure routing-decision latency and dispatch skew.

Key C++ features:

* ranges for filtering, ranking, and transforming venue data.
* `std::execution` for standard-library parallel dispatch or analysis passes.
* `std::jthread`, futures, or a provided worker-pool abstraction.
* value-oriented data structures such as `RoutingPlan` and `ChildOrder`.
* `std::optional` for missing liquidity or unavailable venues.

Suggested classes:

```cpp
class VenueBook;
class RoutingPlan;
class VolumeWeightedRouter;
class LatencyWeightedRouter;
class ParallelDispatcher;
```

---

### Group 4: Exchange Simulator / Integration Platform

Owns the glue that turns three separate projects into one trading system.

Responsibilities:

* Define and maintain shared message contracts.
* Build or complete the exchange simulator.
* Generate deterministic market-data scenarios.
* Provide a simple strategy that consumes BBO updates and emits parent orders.
* Provide one-command startup and scenario execution.
* Collect system-wide logs and metrics.
* Own the final end-to-end demo.

Key C++ features:

* RAII process/session and file ownership.
* deterministic replay with seedable generators.
* structured config loading.
* `std::variant` event journals.
* ranges for metrics aggregation and scenario validation.
* clean interfaces between components.

Suggested classes:

```cpp
class ExchangeSimulator;
class SyntheticFeedGenerator;
class ScenarioRunner;
class MetricsCollector;
class ReplayJournal;
```

Group 4 should publish contracts early, provide mocks for unfinished subsystems,
and maintain a deterministic scenario that all groups can run.

---

## 3. Starter Repository Philosophy

Students should receive a repository that is incomplete but already shaped like a
real system. The assignment should feel like joining an existing codebase.

Recommended balance:

* 40% provided infrastructure.
* 20% incomplete TODO implementations.
* 20% tests, fixtures, and scenario definitions.
* 20% open-ended design and optimization.

The starter code should define the core nouns and boundaries before students
begin. Students should not spend the first week deciding what an `Order`,
`Symbol`, `Price`, or `RiskVerdict` is. They should spend that time implementing
behavior behind stable interfaces.

---

## 4. Proposed Repository Structure

```text
hft_bootcamp_2026/
├── CMakeLists.txt
├── common/
│   ├── include/
│   │   └── hft/
│   │       ├── types.hpp
│   │       ├── money.hpp
│   │       ├── symbol.hpp
│   │       ├── timestamp.hpp
│   │       ├── result.hpp
│   │       ├── endian.hpp
│   │       ├── thread_utils.hpp
│   │       ├── fixed_vector.hpp
│   │       ├── object_pool.hpp
│   │       ├── spsc_ring_buffer.hpp
│   │       ├── socket_handle.hpp
│   │       ├── protocol/
│   │       │   ├── itch_50.hpp
│   │       │   └── ouch_42.hpp
│   │       └── interfaces/
│   │           ├── market_data_sink.hpp
│   │           ├── order_gateway.hpp
│   │           ├── risk_rule.hpp
│   │           └── venue.hpp
│   └── tests/
├── simulator/
│   ├── exchange_simulator.cpp
│   ├── synthetic_feed_generator.cpp
│   └── CMakeLists.txt
├── projects/
│   ├── feed_handler/
│   ├── risk_gateway/
│   ├── smart_order_router/
│   └── integration/
├── scenarios/
│   ├── scenario_001_basic_flow.json
│   └── scenario_002_rejects_and_routing.json
└── tests/
    ├── unit/
    ├── integration/
    └── golden/
```

---

## 5. Shared Domain Types

The starter code should provide strongly typed domain primitives so students do
not pass raw integers everywhere.

Examples:

```cpp
struct Symbol {
    std::array<char, 8> value{};
};

struct Price {
    int64_t ticks{};
};

struct Quantity {
    uint32_t shares{};
};

struct OrderId {
    uint64_t value{};
};

enum class Side : uint8_t {
    Buy,
    Sell
};

enum class TimeInForce : uint8_t {
    Day,
    Ioc
};
```

The starter code can also provide formatting helpers and comparison operators
where they are not the focus of the assignment.

---

## 6. Shared Event Model

A useful way to connect the subsystems is to define a normalized event stream
using `std::variant`.

```cpp
struct AddOrderEvent;
struct CancelOrderEvent;
struct ExecuteOrderEvent;
struct ReplaceOrderEvent;
struct BookUpdate;
struct BboUpdate;
struct OrderRequest;
struct RiskVerdict;
struct FillReport;

using MarketEvent = std::variant<
    AddOrderEvent,
    CancelOrderEvent,
    ExecuteOrderEvent,
    ReplaceOrderEvent
>;

using SystemEvent = std::variant<
    MarketEvent,
    BookUpdate,
    BboUpdate,
    OrderRequest,
    RiskVerdict,
    FillReport
>;
```

This forces students to handle type-safe message flow and gives Group 4 a clean
format for replay journals.

---

## 7. Concepts and Interfaces

Concepts should appear in the starter code, with tests that require students'
types to satisfy them.

Example risk-rule concept:

```cpp
template <typename T>
concept RiskRule = requires(
    T rule,
    const OrderRequest& order,
    const MarketSnapshot& market
) {
    { rule.validate(order, market) } -> std::same_as<RiskVerdict>;
};
```

Example market-data sink concept:

```cpp
template <typename T>
concept MarketDataSink = requires(T sink, const BookUpdate& update) {
    { sink.on_book_update(update) } -> std::same_as<void>;
};
```

Example venue-client concept:

```cpp
template <typename T>
concept VenueClient = requires(T client, const ChildOrder& order) {
    { client.send(order) } -> std::same_as<SendResult>;
};
```

The tests should include compile-time checks:

```cpp
static_assert(RiskRule<MaxOrderSizeRule>);
static_assert(MarketDataSink<BboPublisher>);
static_assert(VenueClient<SimulatedVenueClient>);
```

---

## 8. Data Structures To Provide Incomplete

The repo should include partially implemented data structures that are useful
across projects. These are teaching tools and production-adjacent building
blocks.

### 8.1 `FixedVector<T, N>`

Purpose:

* Fixed-capacity, stack-allocated sequence container.
* No heap allocation.
* Used in hot-path code where capacity is known.

Students complete:

* `push_back`
* `emplace_back`
* `erase_unstable`
* iterators
* bounds checks
* move/copy behavior

Concepts taught:

* templates
* iterator design
* RAII and object lifetime
* avoiding heap allocation

---

### 8.2 `ObjectPool<T, N>`

Purpose:

* Preallocated storage for orders, book nodes, or session objects.
* Avoids `new` and `delete` in the hot path.

Students complete:

* allocation and release by index or handle.
* generation counters to avoid stale handles.
* destructor handling.
* capacity and leak checks.

Concepts taught:

* placement new
* RAII
* move-only handles
* memory ownership

---

### 8.3 `SpscRingBuffer<T, N>`

Purpose:

* Single-producer, single-consumer queue between components.
* Useful for feed-handler-to-strategy or strategy-to-router handoff.

Students complete:

* `try_push`
* `try_pop`
* sequence counters
* memory ordering
* capacity behavior

Concepts taught:

* atomics
* false sharing
* bounded queues
* backpressure

---

### 8.4 `SocketHandle`

Purpose:

* RAII wrapper around an OS socket/file descriptor.
* Prevents descriptor leaks and makes ownership explicit.

Students complete:

* move constructor and move assignment.
* deleted copy operations.
* `close`
* `release`
* validity checks.

Concepts taught:

* RAII
* move semantics
* ownership boundaries
* exception-safe cleanup

Expected tests:

```cpp
static_assert(std::movable<SocketHandle>);
static_assert(!std::copyable<SocketHandle>);
```

---

### 8.5 `OrderBook<SidePolicy>`

Purpose:

* Shared book-building primitive for the feed handler and simulator.
* Can be specialized for bid/ask behavior using side policies.

Students complete:

* insert
* cancel
* replace
* execute
* best bid/offer calculation
* price-time priority behavior

Concepts taught:

* templates
* policy-based design
* vectors and cache locality
* ranges for queries and validation

---

### 8.6 `MessageParser`

Purpose:

* Zero-copy binary parser for ITCH-like and OUCH-like messages.

Students complete:

* parse from `std::span<const std::byte>`.
* length checks.
* endian conversion.
* conversion to normalized `MarketEvent` or `OrderRequest`.

Concepts taught:

* `std::span`
* `std::variant`
* error handling
* protocol boundaries

---

### 8.7 `ScenarioRunner`

Purpose:

* Deterministic test harness owned primarily by Group 4.
* Runs known market scenarios and verifies stable outputs.

Students complete:

* fixed-seed event generation.
* component startup order.
* expected-output checks.
* metrics summary.

Concepts taught:

* deterministic testing
* config-driven execution
* integration boundaries
* replay and observability

---

## 9. Testing Strategy

The tests should guide implementation and enforce modern C++ design.

Example unit tests:

```text
FixedVector.PushBackDoesNotAllocate
FixedVector.EraseUnstableMaintainsValidElements
ObjectPool.ReusesReleasedSlot
SpscRingBuffer.PreservesFifoOrder
SocketHandle.IsMoveOnly
ItchParser.RejectsTruncatedPacket
OrderBook.MaintainsPriceTimePriority
RiskEngine.ReportsFirstFailingRule
SmartOrderRouter.SplitsByBestVenuePrice
ScenarioRunner.SameSeedProducesSameEvents
```

Example compile-time checks:

```cpp
static_assert(RiskRule<MaxOrderSizeRule>);
static_assert(std::movable<SocketHandle>);
static_assert(!std::copyable<SocketHandle>);
static_assert(MarketDataSink<BboPublisher>);
```

Example integration tests:

```text
Scenario001.BasicMarketDataToBbo
Scenario002.ParentOrderRoutesToTwoVenues
Scenario003.RiskRejectsOversizedChildOrder
Scenario004.FullLoopProducesExpectedFillReports
```

---

## 10. Deterministic Scenarios

Group 4 should provide deterministic scenarios so every group can debug against
the same inputs.

Example scenario:

```json
{
  "name": "scenario_001_basic_flow",
  "seed": 42,
  "symbols": ["AAPL", "MSFT", "NVDA"],
  "duration_seconds": 60,
  "market_events_per_second": 10000,
  "venues": [
    { "name": "EXA", "latency_micros": 50 },
    { "name": "EXB", "latency_micros": 200 },
    { "name": "EXC", "latency_micros": 1000 }
  ],
  "risk_limits": {
    "max_order_size": 1000,
    "price_collar_bps": 500,
    "max_messages_per_ms": 20
  },
  "expected": {
    "min_parent_orders": 5,
    "max_reject_rate": 0.20
  }
}
```

The goal is not to build a complex configuration system. The goal is to make the
full project reproducible and gradeable.

---

## 11. Milestones

### Milestone 1: Contracts and Standalone Components

Group 1:

* Parses sample ITCH-like messages.
* Produces BBO updates from canned packets.

Group 2:

* Parses one OUCH-like order.
* Runs at least one risk rule.
* Returns accept/reject.

Group 3:

* Splits one parent order into child orders using fake venue books.

Group 4:

* Publishes message contracts.
* Provides simulator skeleton.
* Provides deterministic scenario format.

Exit criteria:

* All groups compile against `common/`.
* Mock data can flow through each subsystem independently.

---

### Milestone 2: Pairwise Integration

Group 1 and Group 4:

* Feed handler consumes simulator market data.

Group 3 and Group 4:

* SOR consumes mock or real BBO snapshots.

Group 2 and Group 3:

* SOR sends child orders to risk gateway.

Exit criteria:

* Every subsystem has at least one real connection to another subsystem.
* Mocks still exist for unfinished dependencies.

---

### Milestone 3: Full Loop

Required flow:

```text
simulator market data
-> feed handler
-> BBO update
-> simple strategy
-> parent order
-> SOR split
-> risk checks
-> accepted/rejected order
-> exchange simulator fill/reject
-> metrics summary
```

Exit criteria:

* One command runs a deterministic full-loop scenario.
* The run produces logs, metrics, and final fill/reject summaries.

---

### Milestone 4: Optimization and Presentation

Each group presents:

* subsystem architecture.
* correctness tests.
* before/after performance measurements.
* one modern C++ feature that materially improved the design.
* one integration issue they had to solve.

Group 4 additionally presents:

* end-to-end latency.
* scenario replay.
* system-wide metrics.
* final architecture diagram.

---

## 12. Grading Dimensions

| Area | What To Evaluate |
|---|---|
| Correctness | Protocol parsing, order book invariants, risk verdicts, routing behavior |
| C++ Design | RAII, concepts, templates, ownership, clean value types |
| Performance | Hot-path latency, throughput, no avoidable allocations |
| Integration | Stable contracts, mocks, pairwise tests, full-loop demo |
| Testing | Unit tests, integration tests, deterministic replay |
| Explanation | Ability to defend architecture and tradeoffs |

---

## 13. Recommended Instructor Framing

The assignment should be introduced like this:

> You are joining an existing trading systems codebase. The platform team has
> defined the core contracts, shared types, protocol structs, and test harness.
> Your team owns one subsystem. Your job is to complete it without breaking the
> shared interfaces, prove it correct with tests, benchmark the hot path, and
> integrate it into the full trading loop.

This framing makes the project more realistic than a greenfield build. Students
must read existing code, respect interfaces, reason about ownership, and design
within constraints.

The strongest group should own the integration platform because that work demands
the broadest system understanding: they need to keep contracts stable, provide
mocks, unblock other groups, and make the final system observable and runnable.

---

## 14. Practical Constraints

Keep the system ambitious but bounded:

* Prefer synthetic ITCH-like and OUCH-like messages over full protocol coverage.
* Use real protocol-inspired layouts, but keep message types limited.
* Keep networking local-host only.
* Require deterministic scenarios before high-performance tuning.
* Provide mocks for every subsystem boundary.
* Require no-allocation discipline only in explicit hot paths, not everywhere.
* Prefer clear benchmark methodology over impressive but unverifiable numbers.

The target is not a production trading system. The target is a realistic teaching
codebase that exposes students to the engineering pressures of performance,
correctness, modularity, and integration.
