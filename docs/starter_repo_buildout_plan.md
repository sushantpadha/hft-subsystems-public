# Starter-Repo Buildout Plan (for a coding agent)

This plan finishes turning the repo into a shippable **student starter repo**. The
six group-owned subsystems have already been reduced to `// TODO(groupN)` skeletons
(the full reference solution is preserved on the `reference-solution` git branch).
What remains is the **test scaffolding that describes required behaviour**, plus a
set of **README/doc fixes**.

You are acting as an **instructor-side** agent building the starter repo — **not** as
a student. Read the guardrails before doing anything.

---

## 0. Guardrails (read first — do not violate)

1. **Do NOT implement or restore any subsystem solution.** The bodies in these
   files must stay as `// TODO(groupN)` stubs. Your job is to add *tests and docs
   that fail/skip* until a student implements them — never to make them pass by
   writing the subsystem:
   * `exchange/matching/MatchingEngine.cpp`
   * `exchange/gateway/OrderEntryGateway.cpp`
   * `exchange/publisher/MarketDataPublisher.cpp`
   * `trading_firm/feed_handler/FeedHandler.cpp`
   * `trading_firm/risk_gateway/RiskGateway.cpp`
   * `trading_firm/sor/SmartOrderRouter.cpp`
   If you think a stub needs a *signature* change for testability, **stop and flag
   it** (see §4) — do not change public interfaces unilaterally.

2. **The build must stay green; the new behaviour tests must FAIL or SKIP, not
   pass.** A test that passes against a stub is a false green and is worse than no
   test. Target: `cmake --build build` succeeds under `-Wall -Wextra -Werror`;
   `ctest` shows the new tests failing/skipped with a clear "not implemented"
   message, and all existing `common/` primitive tests still pass.

3. **Group numbers must follow README §2.** It is the single source of truth for
   ownership; the other `docs/` files are aligned to it. The authoritative
   ownership is:

   | Group | Subsystems |
   |---|---|
   | 1 | Feed Handler |
   | 2 | Matching Engine |
   | 3 | Order Entry Gateway + Smart Order Router |
   | 4 | Market Data Publisher + Risk Gateway |
   | 5 | Strategy harness, common infra, ScenarioRunner / integration + golden tests |

   Several existing `TODO(group4)` markers in `tests/integration/` and
   `tests/golden/` are mis-attributed — they are **Group 5** (orchestrator) work.
   Fix the attribution as you touch those files.

4. **Mirror the existing test style.** Use `tests/unit/test_subsystems.cpp` as the
   template: GoogleTest, `hft::common::swapNN` for big-endian wire fields, local
   mock structs for interfaces. Keep it readable; match the surrounding idiom.

---

## Phase 1 — Subsystem behaviour tests (the core coding work)

Each subsystem gets unit tests that *describe* the required behaviour from README §1.
They go red until a student implements the subsystem. Wire each new test file into
the relevant `CMakeLists.txt` and link only the libraries it needs.

### 1.1 Matching Engine — Group 2
New file: `tests/unit/test_matching_engine.cpp`. Link `exchange_matching`.
Construct `exchange::matching::MatchingEngine`; drive it only through
`process_order(order, out_accept, out_exec)` (the book is private — observe it via
subsequent crossing orders). Big-endian: build `EnterOrderMessage` fields with
`swap32`.

* `PopulatesOrderAccepted` — after any order, `out_accept.message_type=='A'`,
  token copied through, `order_reference_number != 0`, `order_state` set.
* `RestingOrderDoesNotExecute` — single limit order against an empty book:
  `out_exec.message_type == 0`.
* `CrossesAndExecutes` — rest a sell @ P×10, then send buy @ ≥P ×10: expect
  `out_exec.message_type=='E'`, `swap32(out_exec.executed_shares)==10`,
  `swap32(out_exec.executed_price)==P`.
* `PriceTimePriority` — rest asks @ P1×5 then P2×5 (P1<P2); a buy ×10 @ ≥P2 fills
  the cheaper level first (assert executed_price progression / first fill at P1).
* `PartialFillLeavesRemainder` — buy ×10 against ask ×4: 4 fill now; a later sell
  proves 6 are resting on the bid.

### 1.2 Smart Order Router — Group 3
New file: `tests/unit/test_smart_order_router.cpp`. Link `trading_firm_sor`.
Add a `MockVenueClient : hft::IVenueClient` that records every `send(ChildOrder)`.

* `SplitsParentAcrossVenues` — register 2 mocks, route a parent of qty 100; assert
  both venues received ≥1 child and the summed child quantity == 100.
* `BuildsValidOuchChildOrders` — each `out_child_orders` entry has
  `message_type=='O'`, correct side `'B'/'S'`, `swap32(shares)` matching the slice,
  and **distinct** `user_order_token`s.
* `NoVenuesIsSafe` — with no venues registered, `route_order` does nothing and does
  not crash; `out_child_orders` stays empty.

### 1.3 Risk Gateway — Group 4
Extend `tests/unit/test_subsystems.cpp` (already has `MaxOrderSize`, `PriceCollar`
— currently red, which is correct). Add:

* `RateLimitFiresAtBoundary` — construct with a small `max_msgs_per_ms`; the
  (limit+1)-th order within one window returns `false` with reason `"ERR_RATE"`.
* `AcceptsCleanOrder` — a within-limits, within-collar, normal-size order returns
  `true` and writes an empty reason.

### 1.4 Feed Handler — Group 1
Extend `tests/unit/test_subsystems.cpp` (already has `BasicBbo` — red, correct).
Add:

* `ExecuteReducesBboSize` — AddOrder bid ×100, then OrderExecuted ×40 for that
  order ref; the published BBO size drops to 60.
* `GapDetectionFlagsStaleBook` — feed two packets with non-consecutive sequence
  numbers; assert the handler surfaces the gap (flags stale / logs). **NOTE:** this
  depends on the sequence-number design decision in §4 — if unresolved, create the
  test as `GTEST_SKIP() << "blocked on seq-number design (§4)"`.

### 1.5 Market Data Publisher — Group 4
New file: `tests/unit/test_md_publisher.cpp`. Link `exchange_md_publisher`.
Test over **loopback UDP**: bind a receiver on `127.0.0.1:<port>`, construct the
publisher pointing at it, call `publish_*`, `recv`, and assert the bytes.

* `EmitsBigEndianAddOrder` — after `publish_add_order`, the received frame has the
  `MessageHeader` (`message_type=='A'`) and big-endian body fields matching input.
* `StampsMonotonicSequenceNumber` — two successive publishes carry strictly
  increasing sequence numbers. **Blocked on §4** — skip with a clear message until
  the seq-number field/location is decided.

### 1.6 Order Entry Gateway — Group 3 (integration, not unit)
`run()` is a blocking TCP accept-loop, so cover it in **integration** (§1.7), not as
a unit test — driving it needs a real loopback connection. Do **not** refactor
`run()` to make it unit-testable without flagging it (§4).

### 1.7 Integration + Golden harness — Group 5
Replace the placeholders in `tests/integration/test_scenarios.cpp` and
`tests/golden/test_replay.cpp` with the **named** tests below (re-attribute the
`TODO(group4)` comments to Group 5). They may `GTEST_SKIP()` until the
ScenarioRunner/wiring lands — but the test names must exist so progress is legible:

* `Scenario001.BasicMarketDataToBbo`
* `Scenario002.ParentOrderRoutesToTwoVenues`
* `Scenario003.RiskRejectsOversizedChildOrder`
* `Scenario004.FullLoopProducesExpectedFillReports`
* `Golden.SameSeedProducesSameEvents`

**Phase 1 done when:** all new files build under `-Werror`; `ctest` lists every new
test; behaviour tests are red (or skipped with a reason); no stub was edited to make
a test pass.

---

## Phase 2 — README & doc fixes (formative-assessment quality)

Edit `README.md` (and `AGENTS.md` where noted). These are the assessment-tool gaps.

1. **Fix section numbering.** The assignment runs §0,1,2,3, **§4 (blank)**, 5, 6,
   then **jumps to §8** — §7 is missing. Renumber so sections are contiguous, or
   give §4 real content and add the missing §7. No silent "intentionally left
   blank" gaps in a student-facing spec.
2. **Add grading weights.** `next_steps.md` references a "40/20/20/20" split that
   never appears in the README. Add an explicit points/weighting table (correctness
   vs. interface compliance vs. tests vs. performance-track bonus) so students can
   prioritise. Confirm the exact numbers with the instructor if unsure — flag,
   don't invent.
3. **Name the interface-freeze deadline.** §1 says groups "must agree the exact
   signature in the first session" but sets no artifact/date. Add a concrete
   "interfaces in `common/include/hft/interfaces/` are frozen after Session 1 on
   <DATE>" line. Leave `<DATE>` as a placeholder for the instructor.
4. **Cross-link the AI policy.** §8 prohibits using AI "to solve the problem" but
   doesn't tell students what *is* allowed. Add one sentence pointing to `AGENTS.md`
   as the operative rules, and note the provided scaffolding is fair to build on.
5. **Document the sequence-number requirement in the spec body** (not just code
   TODOs): the MD Publisher must stamp a monotonic sequence number, and the Feed
   Handler's required gap-detection depends on it. Make this explicit in subsystems
   1 and 7. (Implementation of *where* the number lives is §4 below.)

**Phase 2 done when:** README has contiguous sections, a weighting table, a freeze
deadline placeholder, an AI-policy cross-link, and the seq-number requirement stated
on both ends.

---

## Phase 3 — Structural-drift reconciliation (decision required, do not guess)

`docs/next_steps.md` assumes a `projects/<name>/{include,src,tests}` layout (and
stale `build/projects/...` artifacts exist), but the source actually lives under
`exchange/` and `trading_firm/`. Pick **one** direction and apply it consistently:

* **(A) Keep current layout** (`exchange/` + `trading_firm/`) and update
  `docs/next_steps.md` to match, OR
* **(B) Migrate to `projects/`** and move sources + fix all `#include`s and
  `CMakeLists.txt`.

This is an architectural decision with repo-wide blast radius. **Surface a
recommendation and wait for sign-off before executing** — do not migrate silently.
Recommendation to put to the instructor: option (A) (less churn; the current layout
already builds and maps cleanly to the two-cage model in README §1).

---

## 4. Blocking design decision to surface (don't decide alone)

**Where does the wire sequence number live?** README §1 (subsystem 1) says "each
packet carries a monotonic sequence number" as a MoldUDP64 stand-in. The current
`itch_50.hpp` `MessageHeader` carries only `length` + `message_type`. Options:
extend `MessageHeader` with a `sequence_number` field, or add a thin MoldUDP-lite
frame around each ITCH payload. This touches **common infra (Group 5)**, the
**Publisher (Group 4)**, and the **Feed Handler (Group 1)** simultaneously, so it
must be fixed in the frozen interface before those tests can assert on it.

Until it's decided, the seq-number tests (§1.4 `GapDetectionFlagsStaleBook`, §1.5
`StampsMonotonicSequenceNumber`) stay as `GTEST_SKIP()` with a reason referencing
this section. **Flag this to the instructor; do not pick a representation
unilaterally.**

---

## Suggested order of execution

1. Phase 1.1–1.5 unit tests (independent; can be done in any order).
2. Phase 1.7 integration/golden named tests (skipped stubs).
3. Phase 2 README/doc fixes.
4. Surface §3 and §4 decisions; pause for sign-off before acting on them.

## Acceptance checklist

- [ ] `cmake --build build` is green under `-Wall -Wextra -Werror`.
- [ ] No file in §0.1 had its stub body implemented.
- [ ] Every new behaviour test is present in `ctest` output and is **red or
      skipped** (never passing against a stub).
- [ ] All pre-existing `common/` primitive tests still pass.
- [ ] README sections are contiguous; weighting table, freeze date, AI cross-link,
      and seq-number requirement are present.
- [ ] §3 (layout) and §4 (seq-number) are written up as decisions awaiting
      sign-off, not silently resolved.
