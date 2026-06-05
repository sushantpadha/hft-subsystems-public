# HFT Bootcamp Project 1: The High-Speed Feed Handler

*   **Target Audience**: Teams A & B (2 students per team)
*   **Focus**: Inbound market data, asynchronous UDP sockets, zero-allocation parsing, cache-friendly data structures.

---

## 1. System Overview

Your goal is to build a low-latency **Feed Handler** that consumes raw UDP multicast packets carrying NASDAQ ITCH 5.0 market data, decodes them in real time, maintains an L3 Limit Order Book (LOB) with price-time priority, and tracks the Best Bid/Offer (BBO).

```
┌─────────────────────────────────┐
│     Exchange Simulator (UDP)    │
└────────────────┬────────────────┘
                 │ (Raw ITCH 5.0 Packets)
                 ▼
┌─────────────────────────────────┐
│     Network Ingestion Loop      │  <-- epoll/kqueue (Team A) or io_uring (Team B)
└────────────────┬────────────────┘
                 │ (Direct memory reference / span)
                 ▼
┌─────────────────────────────────┐
│      Zero-Copy Message Parser   │  <-- Decodes binary structs & byte-swaps
└────────────────┬────────────────┘
                 │ (Decoded Add/Cancel/Replace event)
                 ▼
┌─────────────────────────────────┐
│     L3 Limit Order Book         │  <-- Contiguous array (A) or pre-allocated pool (B)
└────────────────┬────────────────┘
                 ▼
┌─────────────────────────────────┐
│        BBO Publisher            │  <-- Emits BBO changes (price, qty) to console/file
└─────────────────────────────────┘
```

---

## 2. Core Requirements

1.  **Network Ingestion**: Listen on a UDP port for market data messages.
2.  **Binary Decoding**: Support the following NASDAQ ITCH 5.0 packet structures defined in `hft/itch_50.hpp`:
    *   `MessageHeader` (Length + Type)
    *   `AddOrderMessage` (Type 'A')
    *   `OrderExecutedMessage` (Type 'E')
    *   `OrderExecutedWithPriceMessage` (Type 'C')
    *   `OrderCancelMessage` (Type 'D')
    *   `OrderReplaceMessage` (Type 'U')
3.  **Order Book Reconstruction**:
    *   Track active orders by their `order_reference_number`.
    *   Construct bid and ask queues sorted by price-time priority.
    *   Support multiple stocks (the exchange simulator will send updates for at least 5 different stock tickers concurrently).
    *   Calculate and display the **Best Bid / Best Offer (BBO)** for each stock after every book modification.
4.  **Low-Latency Constraints (No Allocations)**:
    *   No dynamic heap allocations (`new`, `malloc`, `std::vector::resize`, `std::string` copies) are allowed inside the network read and processing loop.
    *   Your code must use the shared thread utility in `hft/thread_utils.hpp` to pin the socket reader thread and the order book processing thread to specific CPU cores.

---

## 3. Team-Specific Architectural Variants

While both teams parse the same UDP feed and update the same order book interface, you must use different structural patterns to highlight the tradeoffs during the Week 5 presentation:

### Team A: Classic Event Loop & Contiguous Search
*   **Networking**: Implement a non-blocking UDP socket wrapper driven by a standard POSIX event loop (`epoll` on Linux, `kqueue` on macOS).
*   **Order Book Storage**: Maintain the active order queues using a flat `std::vector` or `std::array` per stock, keeping bids and asks sorted via binary search (`std::lower_bound`).
*   **Showdown Focus**: How does simple contiguous memory search perform compared to complex structures? What is the system call overhead of `epoll` vs kernel-bypass models?

### Team B: Modern Async I/O & Pre-allocated Arena
*   **Networking**: Implement the socket reading logic using **`io_uring`** (on Linux) or simulated shared-memory queue bypass.
*   **Order Book Storage**: Implement a custom fixed-size memory arena. Maintain the order book using pre-allocated node pools (doubly linked lists indexed by a pre-allocated hash map) to achieve $O(1)$ updates and cancellations.
*   **Showdown Focus**: What is the throughput benefit of `io_uring` submission/completion queues under heavy traffic spikes? Does the overhead of managing pool indices outweigh flat array iteration?

---

## 4. Input Protocols (NASDAQ ITCH 5.0)

Your parser must cast raw UDP buffer slices to the structs in [itch_50.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/itch_50.hpp). Ensure you perform endianness conversions using [endian.hpp](file:///Users/akmal/Projects/2026-tinkercademy-bootcamp-internal/presentation-wk5/common/include/hft/endian.hpp):
*   Prices in ITCH are big-endian `uint32_t` with **4 implied decimal places** (e.g., a field value of `1005000` represents `$100.5000`).
*   Timestamps are `uint8_t[6]` (48-bit nanoseconds since midnight). Use `hft::common::parse_48_bit_ts` to decode them.

---

## 5. Milestones & Evaluation Criteria

### Milestone 1 (End of Week 4)
*   The application binds to a local UDP port, reads packets, decodes ITCH message types correctly, prints order fields (Ticker, Price, Shares, Side) to the screen, and compiles under the native CMake configurations.

### Milestone 2 (End of Week 5)
*   Full L3 order book tracking works.
*   Zero allocations verified (no memory growth detected using dynamic analyzers).
*   Latency microbenchmarks collected using `hft::bench::rdtsc` showing:
    1.  *Socket-to-Parser Latency*: Time from socket read completion to message decoding.
    2.  *Parser-to-Book Latency*: Time to insert/modify the order and recalculate BBO.
*   10-minute presentation comparing results with the other team.
