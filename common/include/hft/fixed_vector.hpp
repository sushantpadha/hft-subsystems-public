#pragma once

#include <array>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace hft {

/**
 * Fixed-capacity, stack-allocated sequence container. 
 * Never performs heap allocations.
 * Optimized for hot-path use cases where maximum size is known at compile time.
 */
template <typename T, std::size_t N>
class FixedVector {
public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    constexpr FixedVector() = default;

    // Element Access
    constexpr T& operator[](std::size_t index) noexcept { return storage_[index]; }
    constexpr const T& operator[](std::size_t index) const noexcept { return storage_[index]; }

    constexpr T& at(std::size_t index) {
        if (index >= size_) [[unlikely]] {
            throw std::out_of_range("FixedVector::at index out of range");
        }
        return storage_[index];
    }

    constexpr const T& at(std::size_t index) const {
        if (index >= size_) [[unlikely]] {
            throw std::out_of_range("FixedVector::at index out of range");
        }
        return storage_[index];
    }

    constexpr T& back() { return storage_[size_ - 1]; }
    constexpr const T& back() const { return storage_[size_ - 1]; }

    // Iterators
    constexpr iterator begin() noexcept { return storage_.data(); }
    constexpr const_iterator begin() const noexcept { return storage_.data(); }
    constexpr iterator end() noexcept { return storage_.data() + size_; }
    constexpr const_iterator end() const noexcept { return storage_.data() + size_; }

    // Capacity
    [[nodiscard]] constexpr bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] constexpr bool full() const noexcept { return size_ == N; }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }
    static constexpr std::size_t capacity() noexcept { return N; }

    // Modifiers
    constexpr void clear() noexcept { size_ = 0; }

    constexpr bool push_back(const T& value) {
        if (size_ >= N) [[unlikely]] return false;
        storage_[size_++] = value;
        return true;
    }

    constexpr bool push_back(T&& value) {
        if (size_ >= N) [[unlikely]] return false;
        storage_[size_++] = std::move(value);
        return true;
    }

    template <typename... Args>
    constexpr T* emplace_back(Args&&... args) {
        if (size_ >= N) [[unlikely]] return nullptr;
        
        // Note: For a true zero-allocation container of complex types, 
        // we might use placement new on aligned storage. 
        // For simple HFT PODs, std::array initialization is often sufficient.
        storage_[size_] = T(std::forward<Args>(args)...);
        return &storage_[size_++];
    }

    constexpr bool insert(std::size_t pos, const T& val){
        if(size_ >= N || pos > size_) [[unlikely]] return false;
        for(std::size_t j = size_; j > pos; --j) storage_[j] = storage_[j-1];
        storage_[pos] = val;
        ++size_;
        
        return true;
    }

    constexpr void erase(std::size_t pos){
        if(pos >= size_) [[unlikely]] return;
        for(std::size_t j = pos; j+1 < size_; ++j) storage_[j] = storage_[j+1];
        --size_;
    }

    /**
     * Removes an element by swapping it with the last element and popping.
     * O(1) complexity, but does not preserve order.
     */
    constexpr void erase_unstable(std::size_t index) {
        if (index < size_) {
            if (index != size_ - 1) {
                storage_[index] = std::move(storage_[size_ - 1]);
            }
            --size_;
        }
    }

    constexpr void pop_back() {
        if (size_ > 0) --size_;
    }

private:
    std::array<T, N> storage_{};
    std::size_t size_{0};
};

}  // namespace hft
