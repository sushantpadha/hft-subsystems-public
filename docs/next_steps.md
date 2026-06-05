# Starter-Repo Buildout — Status & Remaining Work

The repo layout is `exchange/` + `trading_firm/` + `common/` + `tests/`.
The old `projects/<name>/` layout described in earlier drafts of this file was
**not adopted** — all subsystem source lives under the two-cage directories
above. This file has been updated to match reality.

---

## What is already done

The following were completed before this doc was last updated:

* **Reference solution** preserved on the `reference-solution` git branch.
* **Six subsystem stubs** — bodies replaced with `// TODO(groupN)` skeletons
  that compile cleanly under `-Wall -Wextra -Werror`:
  * `exchange/matching/MatchingEngine.cpp`
  * `exchange/gateway/OrderEntryGateway.cpp`
  * `exchange/publisher/MarketDataPublisher.cpp`
  * `trading_firm/feed_handler/FeedHandler.cpp`
  * `trading_firm/risk_gateway/RiskGateway.cpp`
  * `trading_firm/sor/SmartOrderRouter.cpp`
* **Behaviour test scaffolding** in `tests/unit/` — all failing or skipped
  against the stubs:
  * `test_matching_engine.cpp` (Group 2)
  * `test_smart_order_router.cpp` (Group 3)
  * `test_md_publisher.cpp` (Group 4)
  * `test_subsystems.cpp` extended with Group 1 and Group 4 tests
* **Integration & golden placeholders** (`tests/integration/test_scenarios.cpp`,
  `tests/golden/test_replay.cpp`) — named tests exist, all `GTEST_SKIP()`.
* **README fixes** — §4 grading table, §7 milestones/freeze deadline, §8 AI
  policy cross-link to `AGENTS.md`, sequence-number requirement in §1.
* **MoldUDP-lite wire format decided** — `MoldUdpLiteHeader` struct added to
  `common/include/hft/itch_50.hpp`. Every UDP datagram from the MD Publisher
  begins with this 10-byte frame before the ITCH `MessageHeader` + body.

---

## Conventions for all remaining work

* Target C++20. Root `CMakeLists.txt` enforces `-Wall -Wextra -Werror -pedantic`
  under `-O3 -march=native`.
* Use the `hft::` namespace. Interfaces live under `hft/interfaces/`. Protocol
  structs live under `hft/protocol/` (ITCH: `hft/itch_50.hpp`,
  OUCH: `hft/ouch_42.hpp`).
* Every new header gets a test in `common/tests/`. Compile-time checks
  (`static_assert`) are preferred over runtime asserts for static properties.
* Write incomplete code on purpose. The quality bar is in `README.md §4`.
  Mark gaps with `// TODO(groupN): …` backed by failing or skipped tests.
* **Group numbers follow README §2** — not any older draft.
  | Group | Subsystems |
  |---|---|
  | 1 | Feed Handler (`trading_firm/feed_handler/`) |
  | 2 | Matching Engine (`exchange/matching/`) |
  | 3 | Order Entry Gateway (`exchange/gateway/`) + SOR (`trading_firm/sor/`) |
  | 4 | MD Publisher (`exchange/publisher/`) + Risk Gateway (`trading_firm/risk_gateway/`) |
  | 5 | Common infra, Strategy harness, ScenarioRunner, integration/golden tests |

---

## Stream A — `common/` primitives (data structures)

**Owner:** one agent.
**Depends on:** nothing.
**Blocks:** Streams C, D.

### Deliverables

1. **`FixedVector<T, N>`** — fully implemented as the worked example. Include
   `push_back`, `emplace_back`, `erase_unstable`, `operator[]`, `at`,
   `begin`/`end`, const iterators, `clear`, move/copy. Tests cover bounds checks
   and that `erase_unstable` swaps with the back element.
2. **`ObjectPool<T, N>`** — leave incomplete with strong interface:
   `Handle allocate()`, `void release(Handle)`, `T* deref(Handle)`. Generation
   counters must be specified in the header comment. Failing tests:
   `ReusesReleasedSlot`, `StaleHandleReturnsNullptr`, `CapacityExhaustionReturnsInvalid`.
3. **`SpscRingBuffer<T, N>`** — leave incomplete. Header must document: N must
   be power of two, head/tail must be cache-line padded, memory orderings must
   be acquire/release. Failing tests: `PreservesFifoOrder`, `FullBufferRefusesPush`,
   `EmptyBufferRefusesPop`.
4. **`SocketHandle`** — finish `close()` to call `::close(fd_)`; add `release()`
   returning the fd without closing.

### Files

* `common/include/hft/fixed_vector.hpp`
* `common/include/hft/object_pool.hpp`
* `common/include/hft/spsc_ring_buffer.hpp`
* `common/include/hft/socket_handle.hpp`
* `common/tests/test_fixed_vector.cpp`
* `common/tests/test_object_pool.cpp`
* `common/tests/test_spsc_ring_buffer.cpp`
* `common/tests/test_socket_handle.cpp`
* `common/tests/CMakeLists.txt`

---

## Stream B — Protocol & parsing layer

**Owner:** one agent.
**Depends on:** Stream A lightly.

### Deliverables

1. **`hft::endian` audit.** Add `load_be<T>` / `store_be<T>` helpers if missing.
2. **`ItchParser`** — `common/include/hft/protocol/itch_parser.hpp`.
   API: `Result<MarketEvent> parse(std::span<const std::byte>)`. Reference
   implementation for `AddOrderEvent` + `MoldUdpLiteHeader` unwrapping only;
   leave `Cancel`/`Execute`/`Replace` as TODO with failing tests.
3. **`OuchParser`** — `common/include/hft/protocol/ouch_parser.hpp`.
   Reference implementation for `EnterOrder`; leave cancel/replace as TODO.
4. Tests with hand-crafted binary fixtures in
   `common/tests/test_itch_parser.cpp` / `test_ouch_parser.cpp`.

### Files

* `common/include/hft/endian.hpp`
* `common/include/hft/protocol/itch_parser.hpp` (new)
* `common/include/hft/protocol/ouch_parser.hpp` (new)
* `common/tests/test_itch_parser.cpp` (new)
* `common/tests/test_ouch_parser.cpp` (new)
* `common/tests/CMakeLists.txt`

---

## Stream C — Simulator & integration platform (Group 5)

**Owner:** one agent.
**Depends on:** Streams A, B.
**Blocks:** Stream E.

### Deliverables

1. **`ExchangeSimulator`** — `simulator/exchange_simulator.{hpp,cpp}`. Accepts
   OUCH orders, emits ITCH market data using `MoldUdpLiteHeader` framing.
2. **`SyntheticFeedGenerator`** — seeded RNG, deterministic `MarketEvent`
   streams. Full reference implementation.
3. **`ScenarioRunner`** — loads JSON scenario, runs the loop, dumps summary.
4. **`MetricsCollector`** — counters + histograms (p50/p99).
5. **`ReplayJournal`** — append-only journal of `SystemEvent` variants.

### Files

* `simulator/exchange_simulator.{hpp,cpp}`
* `simulator/synthetic_feed_generator.{hpp,cpp}`
* `simulator/scenario_runner.{hpp,cpp}`
* `simulator/metrics_collector.{hpp,cpp}`
* `simulator/replay_journal.{hpp,cpp}`
* `simulator/CMakeLists.txt`

---

## Stream D — Subsystem starter skeletons

The stubs are already in place. What remains for each group is additional
interface surface and tests beyond the initial skeleton.

### D1 — Group 1: Feed Handler (`trading_firm/feed_handler/`)

* `FeedHandler.hpp` — add `is_stale(const hft::Symbol&) -> bool` so
  `GapDetectionFlagsStaleBook` can un-skip (see `tests/unit/test_subsystems.cpp`).
* Confirm `LimitOrderBook` data structures are sufficient for the BBO tests.
* Files: `trading_firm/feed_handler/FeedHandler.hpp`,
  `trading_firm/feed_handler/FeedHandler.cpp`

### D2 — Group 2: Matching Engine (`exchange/matching/`)

* Existing stubs and tests in `tests/unit/test_matching_engine.cpp` are
  complete. No additional interface changes anticipated.
* Files: `exchange/matching/MatchingEngine.hpp`,
  `exchange/matching/MatchingEngine.cpp`

### D3 — Group 3: Order Entry Gateway + SOR

* OEG (`exchange/gateway/`): `run()` is a blocking TCP loop — integration
  coverage is in `tests/integration/test_scenarios.cpp` (Scenario004).
* SOR (`trading_firm/sor/`): stubs and tests in
  `tests/unit/test_smart_order_router.cpp` are complete.
* Files: `exchange/gateway/OrderEntryGateway.{hpp,cpp}`,
  `trading_firm/sor/SmartOrderRouter.{hpp,cpp}`

### D4 — Group 4: MD Publisher + Risk Gateway

* MD Publisher (`exchange/publisher/`): needs `uint64_t next_seq_` member and
  `MoldUdpLiteHeader` prepended in both `publish_*` methods. Tests in
  `tests/unit/test_md_publisher.cpp`.
* Risk Gateway (`trading_firm/risk_gateway/`): tests in
  `tests/unit/test_subsystems.cpp`.
* Files: `exchange/publisher/MarketDataPublisher.{hpp,cpp}`,
  `trading_firm/risk_gateway/RiskGateway.{hpp,cpp}`

---

## Stream E — End-to-end tests, golden replay, CI

**Owner:** Group 5 agent.
**Depends on:** Streams C and D minimally functional.

### Deliverables

1. Wire the ScenarioRunner into `tests/integration/test_scenarios.cpp`
   (Scenario001–004) and `tests/golden/test_replay.cpp` (Golden).
   The test names already exist — just implement the bodies.
2. Store a committed golden journal under `tests/golden/fixtures/`.
3. Add GitHub Actions CI: `.github/workflows/ci.yml`. Matrix: Ubuntu + macOS,
   GCC + Clang. Steps: configure → build → ctest.

### Files

* `tests/integration/test_scenarios.cpp`
* `tests/golden/test_replay.cpp`
* `tests/golden/fixtures/scenario_001.journal`
* `.github/workflows/ci.yml`

---

## Cross-stream coordination

| Touching | Who owns | Rule |
|---|---|---|
| `common/include/hft/itch_50.hpp` | Group 5 | Frozen after Session 1. Changes need Group 5 sign-off. |
| `common/include/hft/interfaces/` | Group 5 | Same — interface freeze applies. |
| Root `CMakeLists.txt` | Group 5 | FetchContent additions (json, benchmark) go here. |
| `common/tests/CMakeLists.txt` | Streams A + B | Simple merge; flag conflicts. |

Anything that crosses streams: stop, write it up, surface it before editing.
