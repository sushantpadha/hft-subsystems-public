# HFT Bootcamp Project 3: Smart Order Router (SOR)

*   **Target Audience**: Teams E & F (2 students per team)
*   **Focus**: Outbound execution routing, parallel dispatch, standard execution policies vs. custom queues, SOLID/DRY design.

---

## 1. System Overview

Your goal is to build a **Smart Order Router (SOR)**. The SOR acts as an execution broker: it receives large "parent" orders from clients and must divide them into smaller "child" orders, routing them concurrently to multiple exchange TCP gateway endpoints to achieve the best average execution price.

```
                  ┌───────────────────────┐
                  │ Client Trading Engine │
                  └───────────┬───────────┘
                              │ (Parent Order request)
                              ▼
                  ┌───────────────────────┐
                  │  Smart Order Router   │
                  └───────────┬───────────┘
                              │
            ┌─────────────────┼─────────────────┐ (Concurrently split)
            ▼                 ▼                 ▼
     ┌─────────────┐   ┌─────────────┐   ┌─────────────┐
     │ Exchange A  │   │ Exchange B  │   │ Exchange C  │  <-- Simulated venues
     │ (Low Lat)   │   │ (Med Lat)   │   │ (High Lat)  │      (TCP connections)
     └─────────────┘   └─────────────┘   └─────────────┘
```

---

## 2. Core Requirements

1.  **Exchange Gateway Simulators**:
    *   Run at least three simulated exchange gateways on different TCP ports.
    *   Each exchange should publish a basic L2 book depth (representing available liquidity) and process incoming orders with customizable simulated latencies (e.g., Exchange A: 50μs, Exchange B: 200μs, Exchange C: 1ms).
2.  **Smart Routing Logic**:
    *   Split parent orders (e.g. "Buy 10,000 shares of AAPL") across exchanges.
    *   *Volume-Weighted Routing*: Route to the exchange that has the lowest ask price, filling up to the available size at that level before routing the remainder to other venues.
    *   *Latency-Weighted Routing*: For Immediate-or-Cancel (IOC) orders, route to the fastest exchange first to avoid slippage.
3.  **Parallel Execution Dispatch**:
    *   The child orders must be dispatched to the TCP connections **concurrently**. Sending them sequentially would allow downstream market participants on the first exchange to see the order and adjust their prices on the second exchange before the second order arrives (a phenomenon known as "latency arbitrage").
4.  **Low-Latency Threading**:
    *   Ensure thread creation overhead is avoided during the hot path. All connection threads or worker threads must be created at startup.

---

## 3. Team-Specific Architectural Variants

Both teams will implement the routing algorithm but will dispatch the child orders concurrently using two completely different C++ multi-threading architectures:

### Team E: Standard C++ Concurrency & Execution Policies
*   **Architecture**:
    *   Utilize C++20 standard concurrency abstractions.
    *   Dispatch the split orders using standard execution policies (`std::execution::par` or `std::execution::par_unseq` over a container of gateway calls) or `std::jthread` spawning from a pre-allocated pool of futures (`std::promise`/`std::future`).
*   **Showdown Focus**: How easy is it to write correct concurrency using standard library patterns? What is the execution overhead of the standard parallel runtime?

### Team F: Custom Lock-Free Work-Stealing Pool
*   **Architecture**:
    *   Design a dedicated thread pool where each worker thread maintains its own lock-free Single-Producer Multi-Consumer (SPMC) ring buffer queue.
    *   When a parent order is split, child order tasks are pushed onto the queues. Threads execute their own tasks, and if they go idle, they attempt to "steal" tasks from other threads' queues.
    *   Avoid mutex locks entirely in the routing path by using atomic read/write pointers and memory barriers (`std::memory_order_relaxed`/`acquire`/`release`).
*   **Showdown Focus**: Does the absolute performance gain of a lock-free work-stealing queue justify the complexity and risk of race conditions?

---

## 4. Output Verification & Metrics

Both teams must track the **Execution Quality**:
1.  **Slippage**: The difference between the expected execution price (based on book depth at the moment of parent order entry) and the actual average execution price returned by the gateway confirmations.
2.  **Dispatch Latency**: The nanosecond-level time variance between the dispatch of the first child order and the final child order. The goal is to minimize this variance (aiming for $< 1\mu\text{s}$) so that they hit the exchanges as simultaneously as possible.

---

## 5. Milestones & Evaluation Criteria

### Milestone 1 (End of Week 4)
*   The SOR connects to three exchange gateway simulators, sends basic OUCH orders over TCP, receives order acknowledgments, and compiles under CMake.

### Milestone 2 (End of Week 5)
*   The execution splitting logic is fully implemented.
*   Latency benchmarks collected using `hft::bench::rdtsc` showing:
    1.  *Routing Decision Latency*: Time to calculate the split.
    2.  *Dispatch Variance (Skew)*: Time delta between first and last child order departure.
*   10-minute presentation comparing the standard library parallel executor (Team E) against the lock-free work-stealing pool (Team F).
