# Brainstorming: HFT-Focused Pair Projects for C++ Bootcamp

This document outlines six customizable, production-adjacent pair-project ideas for the IIT sophomore bootcamp. Each project leverages advanced C++ concepts covered in weeks 1–3, links to their lectures, and provides opportunities to apply SOLID/DRY principles.

---

## Project Ideas Overview

```mermaid
graph TD
    A[Bootcamp Core C++] --> B(1. Ultra-Low-Latency Order Book)
    A --> C(2. Smart Order Router SOR)
    A --> D(3. Poker-Hedged Backtester)
    A --> E(4. Lock-Free IPC Ring Buffer)
    A --> F(5. Nanosecond Pre-Trade Risk Engine)
    A --> G(6. High-Perf Async Network Gateway)

    B --> H[Focus: Cache alignment, zero-alloc, templates]
    C --> I[Focus: Concurrency, sockets/gateways, SOLID design]
    D --> J[Focus: std::execution, ranges, stats modeling]
    E --> K[Focus: Memory barriers, atomics, OS-level IPC]
    F --> L[Focus: Template metaprogramming, compile-time logic]
    G --> M[Focus: io_uring, epoll/kqueue, zero-copy, RDMA ideas]
```

---

## 1. Ultra-Low-Latency L3 Order Book & Parser
**Focus**: *Memory optimization, Zero-Allocation parsing, Cache locality.*

### HFT Context
HFT systems receive binary packets (e.g., Nasdaq ITCH protocol) containing additions, updates, execution, and cancellations of orders. Maintaining the current state of the market (the L3 order book) with minimal latency is essential.

### Project Description
Students build a raw binary message parser and a low-latency L3 order book. They will parse simulated binary exchange feed files or UDP packets, maintain a book with ask/bid levels, and output BBO (Best Bid/Offer) updates.

### C++ Concepts Utilized
*   **Concepts & Templates**: Abstracting order books to support different data types or side-policies (compile-time polymorphism).
*   **RAII**: Managing custom arenas or static pre-allocated memory buffers.
*   **Cache Friendliness**: Using flat arrays/dense maps (`std::vector` + binary search or cache-aligned nodes) instead of pointer-heavy structures like `std::map`.

---

## 2. Smart Order Router (SOR) & Multi-Gateway Simulator
**Focus**: *Concurrency, Design Patterns, Execution & Routing.*

### HFT Context
Execution desks must split a large order across multiple exchanges to minimize market impact, capture liquidity, and avoid sending signals to competitors. 

### Project Description
Students design a Smart Order Router. They will simulate 3 different exchange gateways, each presenting different latency profiles and liquidity structures. The SOR must route orders concurrently, manage fills, and optimize execution prices.

---

## 3. Parallelized Backtester with Poker-Themed Derivative Hedging
**Focus**: *Concurrency, `std::execution`, Data Streams, Simulation.*

### HFT Context
Before trading a strategy, quantitative researchers run historical simulations (backtests) on TBs of tick data. High execution speed allows them to sweep parameters and optimize strategies rapidly.

### Project Description
Create a multi-threaded backtester. The strategy will make markets or trade synthetic options based on **Poker hand probabilities** (linking to their poker-playing sessions). For example, pricing a derivative that pays out based on the reveal of community cards in Texas Hold'em.

---

## 4. Lock-Free IPC Ring Buffer (Shared Memory)
**Focus**: *Low-Level Concurrency, Memory Models, Atomics.*

### HFT Context
Internal latency within a trading server is optimized by passing messages between execution paths (e.g., Feed Handler $\rightarrow$ Strategy $\rightarrow$ Risk Engine) via shared memory without context switching to the OS kernel.

### Project Description
Implement a lock-free Single-Producer Single-Consumer (SPSC) or Multi-Producer Single-Consumer (MPSC) Ring Buffer utilizing POSIX shared memory (`shm_open`, `mmap`).

---

## 5. Nanosecond Pre-Trade Risk Engine
**Focus**: *Metaprogramming, Compile-time validation, Branch optimization.*

### HFT Context
Pre-trade risk engines must validate that outgoing orders conform to regulatory limits (e.g., max size, daily limit, fat-finger protection) in under 100 nanoseconds.

### Project Description
Design an ultra-low-latency risk engine that evaluates orders against a modular set of rules. The interface must use template-based policy assembly to combine rules (e.g. RateLimiter, CreditLimitChecker, PriceCollar) at compile time to avoid virtual function overhead.

---

## 6. High-Performance Asynchronous Network Gateway
**Focus**: *Linux Asynchronous Socket IO (`io_uring`/`epoll`), Zero-Copy Serialisation, Network Abstraction.*

### HFT Context
Trading systems read/write orders and market data from exchanges over network protocols. To scale connections to hundreds of exchange partitions without blocking, developers use asynchronous event loops (`epoll`, `kqueue`, `io_uring`) or bypass kernel sockets via user-space TCP stacks or RDMA.

---

## System-Wide Integration: The Closed-Loop Trading System

When these three core projects are complete, they can be wired together to create an end-to-end, high-frequency loop. This shows the students how their components interact to form a unified trading server.

### Integrated System Architecture
```
                         ┌──────────────────────────────────┐
                         │   Exchange Simulator (UDP/TCP)   │
                         └──────┬────────────────────▲──────┘
         1. UDP Market Data     │                    │ 5. TCP OUCH Orders
         (NASDAQ ITCH 5.0 feed) │                    │ (Approved Trades)
                                ▼                    │
     ┌──────────────────────────────────────┐        │
     │  Project 1: High-Speed Feed Handler  │        │
     └──────────────────┬───────────────────┘        │
                        │ 2. Live BBO                │
                        │    Market Updates          │
                        ▼                            │
     ┌──────────────────────────────────────┐        │
     │      Mock C++ Trading Strategy       │        │
     │ (Calculates trading triggers / signals)       │
     └──────────────────┬───────────────────┘        │
                        │ 3. Parent Order            │
                        │    Request                 │
                        ▼                            │
     ┌──────────────────────────────────────┐        │
     │     Project 3: Smart Order Router    │        │
     └──────────────────┬───────────────────┘        │
                        │ 4. Concurrent Child        │
                        │    Order Splits            │
                        ▼                            │
     ┌──────────────────────────────────────┐        │
     │ Project 2: Pre-Trade Risk Gateways   │────────┘
     │  (Validates order parameters & rate) │
     └──────────────────────────────────────┘
```

### The Live Execution Sequence
1.  **Inbound Feed Ingestion**: The **Exchange Simulator** publishes UDP packets containing ITCH updates. **Project 1 (Feed Handler)** processes these packets asynchronously, updates its internal order book, and exposes the latest Best Bid/Offer (BBO) feed.
2.  **Signal Generation**: A lightweight **Trading Strategy** (provided as a helper script or coded by the instructor) reads the BBO feed. If a price change triggers a signal (e.g., cross-asset arbitrage or options hedging), it triggers an order.
3.  **Routing Split**: The strategy sends a large parent order to **Project 3 (Smart Order Router)**. The SOR checks available size across exchanges (queried from the Feed Handler) and splits the order.
4.  **Risk Verification & Dispatch**: The SOR dispatches child orders concurrently using TCP to the respective **Project 2 (Pre-Trade Risk Gateways)**. Each Gateway checks the child order against limits (e.g., preventing credit breaches or rate violations).
5.  **Exchange Execution**: Approved orders are pushed to the **Exchange Simulator** TCP sockets. Rejections or execution reports are returned back up the chain to update the strategy's state.

---

## Recommended 10-Minute Presentation Rubric

To make the presentation effective, students should structure their 10 minutes as follows:

| Time | Section | Focus |
|---|---|---|
| **2 Mins** | **Problem Statement & Architecture** | How they modeled the system. Highlight DRY/SOLID choices. |
| **5 Mins** | **C++ Optimization Showdown** | **Before/After** latency microbenchmarks. Explain the C++ mechanisms that made it faster (e.g., cache layouts, std::execution, atomics). |
| **2 Mins** | **Verification & Correctness** | How they proved their low-latency optimization did not introduce race conditions or memory leaks (ThreadSanitizer/Valgrind/Tests). |
| **1 Min** | **Q&A** | Defence of their design patterns. |
