#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <new>

namespace hft {

/**
 * Single-producer, single-consumer lock-free ring buffer.
 * N must be a power of two for efficient indexing.
 */
template <typename T, std::size_t N>
class SpscRingBuffer {
    static_assert((N & (N - 1)) == 0, "Capacity N must be a power of two");

public:
    static constexpr std::size_t capacity() noexcept { return N; }

    SpscRingBuffer() : head_(0), tail_(0) {}

    bool try_push(const T& value) {
        const std::size_t current_head = head_.load(std::memory_order_relaxed);
        const std::size_t current_tail = tail_.load(std::memory_order_acquire);

        if (((current_head + 1) & (N - 1)) == current_tail) {
            return false; // Full
        }

        storage_[current_head] = value;
        head_.store((current_head + 1) & (N - 1), std::memory_order_release);
        return true;
    }

    bool try_push(T&& value) {
        const std::size_t current_head = head_.load(std::memory_order_relaxed);
        const std::size_t current_tail = tail_.load(std::memory_order_acquire);

        if (((current_head + 1) & (N - 1)) == current_tail) {
            return false; // Full
        }

        storage_[current_head] = std::move(value);
        head_.store((current_head + 1) & (N - 1), std::memory_order_release);
        return true;
    }

    bool try_pop(T& out) {
        const std::size_t current_tail = tail_.load(std::memory_order_relaxed);
        const std::size_t current_head = head_.load(std::memory_order_acquire);

        if (current_tail == current_head) {
            return false; // Empty
        }

        out = std::move(storage_[current_tail]);
        tail_.store((current_tail + 1) & (N - 1), std::memory_order_release);
        return true;
    }

    bool empty() const noexcept {
        return head_.load(std::memory_order_acquire) == tail_.load(std::memory_order_acquire);
    }

private:
    static constexpr std::size_t CacheLineSize = 64;

    alignas(CacheLineSize) std::atomic<std::size_t> head_;
    alignas(CacheLineSize) std::atomic<std::size_t> tail_;
    
    // Ensure storage starts on its own cache line to avoid false sharing with head/tail
    alignas(CacheLineSize) std::array<T, N> storage_;
};

}  // namespace hft
