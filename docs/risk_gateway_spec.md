# HFT Bootcamp Project 2: The Pre-Trade Risk Gateway

*   **Target Audience**: Teams C & D (2 students per team)
*   **Focus**: Outbound order entry, non-blocking TCP sockets, compile-time vs runtime polymorphism, nanosecond-level profiling.

---

## 1. System Overview

Your goal is to build an **Order Entry Gateway** that accepts TCP connections from simulated client trading strategies, parses order requests using the NASDAQ OUCH 4.2 protocol, runs them through a modular **Pre-Trade Risk Engine**, and forwards approved orders to the exchange (or returns a reject message if a rule is violated).

```
┌─────────────────────────────────┐
│     Client Trading Strategy     │
└────────────────┬────────────────┘
                 │ (TCP: EnterOrder 'O')
                 ▼
┌─────────────────────────────────┐
│       Order Entry Gateway       │  <-- TCP Socket Event Loop
└────────────────┬────────────────┘
                 │ (Direct cast to packed OUCH struct)
                 ▼
┌─────────────────────────────────┐
│     Pre-Trade Risk Engine       │  <-- Evaluates credit, size, and rate limits
│  (Runtime vtable vs templates)  │
└────────┬────────────────┬───────┘
         │ (Pass)         │ (Fail)
         ▼                ▼
┌────────────────┐ ┌────────────────┐
│ Forward Order  │ │  Reject Order  │  <-- Returns OrderRejected ('J') to Client
│  to Exchange   │ │   to Client    │
└────────────────┘ └────────────────┘
```

---

## 2. Core Requirements

1.  **Network Engine**: Build a non-blocking TCP server that manages multiple concurrent client trading connections.
2.  **OUCH 4.2 Protocol Support**: Decode client requests and serialize server responses using structures defined in `hft/ouch_42.hpp`:
    *   `EnterOrderMessage` (Type 'O')
    *   `CancelOrderMessage` (Type 'X')
    *   `OrderAcceptedMessage` (Type 'A' - outbound confirmation)
    *   `OrderRejectedMessage` (Type 'J' - outbound rejection)
3.  **Modular Risk Engine**: Implement at least three risk validation rules:
    *   **Rule A: Price Collar**: Reject buy orders priced $X\%$ above the current market price or sell orders $Y\%$ below.
    *   **Rule B: Max Order Size**: Reject any single order requesting more than $N$ shares.
    *   **Rule C: Message Rate Limiter**: Reject orders if the client exceeds $M$ messages per millisecond (uses a sliding window or token-bucket rate limiter).
4.  **Low-Latency Constraints**:
    *   The gateway must achieve sub-microsecond processing times.
    *   No dynamic heap allocations inside the critical path (after clients are connected and trading starts).
    *   Use `hft/thread_utils.hpp` to pin the gateway network thread.

---

## 3. Team-Specific Architectural Variants

You will implement the modular Risk Engine using completely different C++ design patterns to compare the execution cost of polymorphism:

### Team C: Runtime Polymorphic (OOP Composite)
*   **Architecture**: Define a clean, object-oriented structure matching SOLID design:
    *   An abstract class `IRiskRule` with a virtual function `bool validate(const EnterOrderMessage& order)`.
    *   Concrete implementations: `PriceCollarRule`, `MaxOrderSizeRule`, `RateLimitRule`.
    *   A `RiskComposite` class that iterates through a `std::vector<std::unique_ptr<IRiskRule>>` to check each order.
*   **Showdown Focus**: How clean is the code to extend (Open-Closed Principle)? What is the latency overhead of virtual tables (vtable lookups) and pointer dereferences?

### Team D: Compile-Time Policy Engine (Static Templates)
*   **Architecture**: Design a compile-time risk compiler using templates and concepts:
    *   Define a concept `template<typename T> concept RiskRule = requires(T rule, const EnterOrderMessage& order) { { rule.validate(order) } -> std::same_as<bool>; };`
    *   Implement rules as header-only structs.
    *   Assemble the engine using template parameters (e.g., `RiskEngine<PriceCollarRule, MaxOrderSizeRule, RateLimitRule>`). This allows the compiler to fully inline and optimize away any interface calls.
*   **Showdown Focus**: How does compile-time rule assembly impact build times vs. execution speeds? Can the compiler fully optimize out checks using branch-prediction hints (`[[likely]]`/`[[unlikely]]`)?

---

## 4. Input Protocols & Conversion

Orders will arrive in big-endian over TCP.
*   Casts raw bytes directly to packed structures in [ouch_42.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/ouch_42.hpp).
*   Perform byte-swaps on prices, shares, and timestamps using [endian.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/endian.hpp).

---

## 5. Milestones & Evaluation Criteria

### Milestone 1 (End of Week 4)
*   The TCP server accepts client connections, reads raw OUCH `EnterOrderMessage` packets, decodes them, and prints confirmation details to stdout.

### Milestone 2 (End of Week 5)
*   The Risk Engine successfully filters and rejects/approves orders.
*   Latency microbenchmarks collected using `hft::bench::rdtsc` showing:
    1.  *Parse Latency*: Time from socket read to packed struct casting.
    2.  *Risk Evaluation Latency*: Time spent running the order through the three risk rules.
*   10-minute presentation demonstrating the nanosecond performance delta between Team C (runtime OOP) and Team D (compile-time templates).
