# Provided-Infrastructure Plan — the AI-free / instructor-supplied split

**Goal:** keep the *educational* parts (book-building, matching, risk rules,
routing, signal logic, P&L state) AI-free and student-built, while removing the
*tedious, error-prone, non-educational* parts (binary encode/decode, socket
plumbing, header framing) from the critical path by **providing them as trusted
infrastructure**. This lets 12 students finish a large system in the time
available without diluting what they actually learn.

This document (a) corroborates the instructor's provide-fully / provide-partially
split against what is *actually* in the repo today, and (b) gives a concrete
build plan for the gap.

---

## 0. The one structural principle: directory = policy boundary

Make the provide/build line **physical**, so the AI policy is enforceable by
location instead of by honour:

| Location | Status | AI policy |
|---|---|---|
| `common/` | **Provided, trusted infrastructure.** Read it, depend on it, don't reimplement it. | AI use is **unrestricted** — it is not graded work. |
| `exchange/`, `trading_firm/` | **Graded student work.** The `// TODO(groupN)` bodies. | AI as **teaching assistant only**, per `AGENTS.md`. |

Everything below that is "provide fully" lands in `common/`. Everything "provide
partially" keeps its skeleton in `exchange/` or `trading_firm/`. The new ITCH/OUCH
**codec belongs in `common/`** — it is the headline missing piece.

This principle is already ~80% true; this plan finishes it and writes it down.

---

## 1. Corroboration: instructor's "provide fully" list vs. repo reality

| Instructor item | Repo reality today | Action |
|---|---|---|
| `itch_codec` / `ouch_codec` (encode/decode) | **Missing.** Encoding is hand-rolled inline in `feed_publisher.cpp`, `scenario_player.cpp`, the `MarketDataPublisher` stub, and unit tests. Students would re-hand-roll it again in FeedHandler + OEG + MD Publisher. This is the exact schema-drift / "12 students debugging byte layouts" risk. | **BUILD — top priority.** §2 |
| Big-endian read/write helpers | **Done.** `common/include/hft/endian.hpp` (`swap16/32/64`, `parse_48_bit_ts`). | Extend with typed `load_be<T>`/`store_be<T>` (§2.1). |
| Message enums + fixed-width structs | **Done.** `itch_50.hpp`, `ouch_42.hpp` (+ `MoldUdpLiteHeader`). | None — already trusted infra. |
| TCP `read_exact` / `write_all` | **Missing.** The OEG stub even tells students to use `MSG_WAITALL` but supplies no helper. | **BUILD.** §3 |
| UDP multicast send/recv wrapper | **Missing.** Hand-rolled `socket()/sendto()` in `feed_publisher` and the MD Publisher stub. | **BUILD.** §3 |
| Sequence / framing helper | **Partial.** `MoldUdpLiteHeader` struct exists; no parse/track helper. | **BUILD — detect only, not react.** §4 |
| Golden binary fixtures per message | **Missing.** | **BUILD — the trust anchor.** §5 |
| Stub implementations for every interface | **Done this session.** Six subsystems are compiling `TODO(groupN)` stubs; all 8 interfaces exist. | None. |
| Minimal end-to-end smoke scenario | **Partial.** `scenario_player` + scenario JSONs exist; the integration smoke test is still `GTEST_SKIP()`. | **FINISH.** §6 |

**Verdict:** the analysis is correct. Three boxes (endian, structs, stubs) are
already checked. The real missing infrastructure is the **codec**, the
**socket helpers**, the **sequence tracker**, and the **golden fixtures** — plus
doc changes to make the policy legible (§7).

---

## 2. The ITCH/OUCH codec (the headline deliverable)

New files, all in `common/`:

* `common/include/hft/protocol/itch_codec.hpp`
* `common/include/hft/protocol/ouch_codec.hpp`

Header-only is fine (these are small, branch-light, and benefit from inlining;
it also keeps `hft_common` an INTERFACE library). If you prefer a `.cpp`, add a
`common/src/` and switch `hft_common` to a STATIC lib — but header-only is the
lower-friction choice and matches the existing layout.

### 2.1 Scope — draw this line precisely

The codec is **pure functions over bytes and POD structs. Nothing else.**

```cpp
namespace hft::protocol::itch50 {
  // decode: validate length, byte-swap fields, return a typed message.
  Result<AddOrderMessage>      decode_add_order(std::span<const std::byte>);
  Result<OrderExecutedMessage> decode_executed(std::span<const std::byte>);
  // encode: byte-swap fields into a caller-provided buffer, return bytes written.
  size_t encode_add_order(const AddOrderMessage&, std::span<std::byte> out);
  size_t encode_executed (const OrderExecutedMessage&, std::span<std::byte> out);
  // framing: wrap/unwrap the MoldUdpLiteHeader + MessageHeader envelope.
  size_t frame  (std::span<const std::byte> payload, uint64_t seq, std::span<std::byte> out);
  Result<FrameView> unframe(std::span<const std::byte> datagram); // -> {seq, msg_type, body span}
}
```

Mirror for `ouch42`: `EnterOrderMessage`, `OrderAccepted`, `OrderExecuted`,
`OrderRejected`, `OrderCancelled`.

**In scope (tedious, provide it):** length checks, endianness, field copy,
MoldUDP-lite framing, the `message_type` discriminator switch that returns which
struct, truncation/short-packet rejection.

**OUT of scope (educational, students keep it):**
* Any limit-order-**book** mutation. The codec returns an `AddOrderMessage`; it
  does **not** call `book.add_order()`.
* Any **matching**, crossing, or execution generation.
* Any **risk** decision, **routing** decision, or **BBO** computation.
* Any **gap reaction** policy (that's §4 + the Feed Handler's graded work).

> **The litmus test:** if a function reads or writes a price/qty *as bytes*, it's
> codec. If it *decides anything* with that price/qty, it's student work and must
> not be in `common/`.

### 2.2 Why this doesn't hollow out any group

Checked against all seven subsystems:

* **Matching Engine (G2):** never touches the wire — it consumes
  `EnterOrderMessage` structs and emits `OrderAccepted`/`OrderExecuted` structs.
  Codec is irrelevant to its lesson. **Unaffected.**
* **MD Publisher (G4):** its lesson is *mapping a match event to the right ITCH
  message and fields*; encoding those fields to bytes is not. Codec removes the
  byte-twiddling, leaves the mapping. **Lesson intact.**
* **Order Entry Gateway (G3):** lesson is the connection/accept/state flow and
  calling the engine; OUCH deserialization is plumbing. **Lesson intact.**
* **Feed Handler (G1):** lesson is the L3 book + BBO + stale handling; ITCH
  decoding is plumbing. **Lesson intact** (see §8 dial-back).
* **SOR / Risk / Strategy:** never touch raw wire. **Unaffected.**

No subsystem's graded core is removed by providing the codec.

---

## 3. Networking helpers (`common/include/hft/net/`)

Small RAII wrappers built on the existing `SocketHandle`. Provided & trusted.

* `udp.hpp` — `UdpSender(ip, port)` with `send(std::span<const std::byte>)`, and
  `UdpReceiver(port)` with `recv(buf) -> Result<size_t>` and a settable timeout.
  Factor the duplicated `socket()/sendto()` out of `feed_publisher`,
  `scenario_player`, and the MD Publisher stub into this.
* `tcp.hpp` — `read_exact(fd, span)` and `write_all(fd, span)` that loop over
  partial reads/writes (the bug that would otherwise eat a day of G3's time),
  plus a thin `TcpListener` (SO_REUSEADDR, bind, listen, accept).

These do **no** protocol work — they move bytes. The OEG keeps writing its own
accept/dispatch *flow* using `read_exact`; it just doesn't fight `recv` returning
short.

---

## 4. Sequence tracker — detect, don't react (`common/include/hft/protocol/sequence.hpp`)

This is the subtle one. The README (§1, subsystem 1) lists **stale-book handling
as graded student work**, so the helper must stop at *detection*:

```cpp
struct SeqStatus { enum Kind { Ok, Gap, Duplicate } kind; uint64_t missing; };
class SequenceTracker {
  SeqStatus observe(uint64_t seq);   // pure: compares to last, reports Gap(n)/Dup/Ok
};
```

* **Provided (infra):** extract the sequence number from the frame (that's §2
  `unframe`), and the arithmetic that says "you jumped from 7 to 10, gap of 2."
* **Student (graded):** what to *do* about a `Gap` — flag the book stale, log,
  request a snapshot/retransmit. The Feed Handler owns the policy.

This keeps the tedious header-parsing off the students while preserving the one
piece of MoldUDP machinery the README explicitly wants them to *reason about*.

---

## 5. Golden binary fixtures — the trust anchor (`common/tests/fixtures/`)

For each ITCH and OUCH message type, commit a small `.bin` capture plus a test:

* `decode(fixture_bytes) == expected_struct` (the struct built in code), and
* `encode(expected_struct) == fixture_bytes` (round-trip).

Lives in `common/tests/` (already the home of trusted primitive tests). Two
payoffs: (1) a group can categorically say "the protocol layer is not my bug,"
and (2) the fixtures double as a wire-format reference when students debug their
*own* subsystem against the codec. Generate them once from the codec itself and
freeze them.

---

## 6. Finish the end-to-end smoke loop

`scenario_player` + the scenario JSONs already exist. What's missing is a wired,
non-skipped smoke test proving the provided pieces form a loop *before* students
replace any part. Use the reference solution (on the `reference-solution` branch)
behind the interfaces to make `Scenario001.BasicMarketDataToBbo` actually run in
`--deterministic` mode, so day 1 a group sees green end-to-end and then knocks
out the piece they own.

---

## 7. Companion doc changes (required, not optional)

The code split is only half the policy; the docs must express the two tiers or
students won't know the line.

1. **`AGENTS.md` — make it two-tier.** Today it's a blanket "don't write
   functions / don't complete TODOs." Add up top: *infrastructure in `common/`
   is provided and trusted — you may use AI freely to understand or extend it;
   the graded subsystem work in `exchange/` and `trading_firm/` is AI-as-TA only,
   per the rules below.* Without this, the policy contradicts the very thing we're
   now allowing.
2. **README §8** — one line pointing at the `common/` vs subsystem distinction so
   the spec and `AGENTS.md` agree.
3. **`json.hpp` redundancy — pick one.** There are now **two** nlohmann copies:
   the vendored `common/include/hft/json.hpp` (v3.11.2, used by nobody) and the
   FetchContent `nlohmann_json` v3.11.3 I added for `scenario_player`.
   * **Recommend:** delete the vendored 24.6k-line header, standardize on
     FetchContent (single, versioned source).
   * **Unless** air-gapped student builds matter — then keep the vendored header
     and drop the FetchContent. Either way, **not both.** *Decision required.*

---

## 8. Refinement to the instructor's "provide partially" table

Largely correct. One dial-back for integrity, one caution:

* **Feed Handler — trim "provide decoded ITCH message dispatch."** Provide the
  *codec* (bytes→typed message) and the *UDP receive loop*, but let students
  write the ~10-line `handle_packet` switch that maps `message_type` → their book
  call. That switch is where they connect protocol to their own data structure —
  cheap to write, and the seam worth keeping graded. Provide **one worked
  dispatch arm** as the pattern, not the whole switch.
* **Matching Engine — "test harness" is the right amount, but watch the book.**
  G1 (feed book) and G2 (matching book) are *different* lessons (passive replay
  vs. authoritative price-time crossing), so it's fine that both build a book.
  Just don't let the provided ME "test harness" include a working book — give it
  fixtures and assertions (the §5 style), not an implementation.

Everything else in the partial table (OEG flow, Risk rules, SOR slicing/venue
choice/metrics, Strategy signal+state) is correctly left to students and already
matches the current stubs.

---

## 9. Suggested execution order

1. **Codec** (§2) + extend `endian` with `load_be`/`store_be`. Everything else
   leans on it.
2. **Golden fixtures + round-trip tests** (§5) — lock the codec's behaviour.
3. **Net helpers** (§3); refactor `feed_publisher` / `scenario_player` /
   MD-Publisher stub to use them (proves they're sufficient).
4. **SequenceTracker** (§4).
5. **Doc changes** (§7) + **json decision**.
6. **Wire the smoke loop** (§6).
7. Re-point each subsystem's `TODO(groupN)` comments at the new helpers (e.g.
   FeedHandler TODO → "decode with `itch50::decode_add_order`, then update your
   book"), so students discover the provided tools at the point of use.

## 10. Acceptance checklist

- [ ] `common/` contains the codec, net helpers, and sequence tracker; no book /
      matching / risk / routing / BBO logic leaked into any of them.
- [ ] Round-trip + golden-fixture tests pass for every ITCH and OUCH message type.
- [ ] `feed_publisher`, `scenario_player`, and the MD-Publisher stub all encode
      via the codec and send via the net wrapper (no remaining hand-rolled
      `swapNN` + `sendto`).
- [ ] The six subsystem `TODO(groupN)` bodies are unchanged in scope — still
      red/skipped, now pointing at the provided helpers.
- [ ] `AGENTS.md` and README §8 state the two-tier (`common/` trusted vs.
      subsystem graded) policy.
- [ ] Exactly one nlohmann/json source remains.
- [ ] `Scenario001.BasicMarketDataToBbo` runs green via the reference solution in
      `--deterministic` mode.
- [ ] Build stays clean under `-Wall -Wextra -Werror`; student behaviour tests
      stay red/skipped (a codec must never make a *subsystem* test pass).
