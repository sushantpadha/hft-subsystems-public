#pragma once

#include <algorithm>
#include <array>
// #include <atomic>
#include <cmath>
#include <cstddef>
#include <concepts>

namespace hft
{

// used in SEContext; size must be a power of 2 and type be integral
template <std::integral T, std::size_t N> class RollingBuffer
{
    static_assert((N & (N - 1)) == 0, "Capacity N must be a power of two");
public:
    RollingBuffer() : storage_{}, head_{0uz}, sum_{}, sum_sq_{}, fill_count_{0uz}
    {
    }

    static constexpr std::size_t capacity() noexcept { return N; }

    void update(const T & val) {
        sum_ += (val - storage_[head_]);
        sum_sq_ += (val * val - storage_[head_] * storage_[head_]);
        storage_[head_] = val;
        head_ = (head_ + 1) & (N - 1);
        fill_count_ += (fill_count_ < N);
    }

    // callers must not query an empty buffer; check full() to skip warm-up
    T sum() const { return sum_; }
    T avg() const { return sum_ / static_cast<T>(fill_count_); }
    T avg_sq() const { return sum_sq_ / static_cast<T>(fill_count_); }
    T stddev() const {
        const T var = avg_sq() - avg() * avg(); // can be <0
        return static_cast<T>(std::sqrt(static_cast<double>(std::max(var, T{}))));
    }

    // check if the buffer is full / warmed up
    bool full() const { return fill_count_ >= N; }

private:
    static constexpr std::size_t CacheLineSize = 64;
    
    alignas(CacheLineSize) std::array<T, N> storage_;
    // ! explore later
    // alignas(CacheLineSize) std::atomic<std::size_t> head_;
    // std::atomic<T> avg_;

    std::size_t head_;
    T sum_; // exact running sums; divide only on read to avoid drift
    T sum_sq_;
    std::size_t fill_count_;
};

} // namespace hft
