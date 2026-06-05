#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace hft {

/**
 * Preallocated pool for hot-path objects.
 * Uses a free-list and generation counters to provide safe handles.
 */
template <typename T, std::size_t N>
class ObjectPool {
public:
    struct Handle {
        uint32_t index{0xFFFFFFFF};
        uint32_t generation{0};

        bool operator==(const Handle&) const = default;
        bool valid() const noexcept { return index != 0xFFFFFFFF; }
    };

    ObjectPool() {
        for (uint32_t i = 0; i < N; ++i) {
            free_list_[i] = i;
        }
        free_top_ = N;
    }

    static constexpr std::size_t capacity() noexcept { return N; }

    /**
     * Allocates an object from the pool.
     * Returns a handle to the object.
     */
    Handle allocate() {
        if (free_top_ == 0) [[unlikely]] return Handle{};

        uint32_t index = free_list_[--free_top_];
        return Handle{index, generations_[index]};
    }

    /**
     * Releases an object back to the pool.
     * Increments the generation counter to invalidate existing handles.
     */
    void release(Handle handle) {
        if (!handle.valid() || handle.index >= N) [[unlikely]] return;
        if (handle.generation != generations_[handle.index]) [[unlikely]] return;

        generations_[handle.index]++;
        free_list_[free_top_++] = handle.index;
    }

    /**
     * Dereferences a handle to get a pointer to the object.
     * Returns nullptr if the handle is stale or invalid.
     */
    T* deref(Handle handle) noexcept {
        if (!handle.valid() || handle.index >= N) [[unlikely]] return nullptr;
        if (handle.generation != generations_[handle.index]) [[unlikely]] return nullptr;

        return &storage_[handle.index];
    }

    const T* deref(Handle handle) const noexcept {
        if (!handle.valid() || handle.index >= N) [[unlikely]] return nullptr;
        if (handle.generation != generations_[handle.index]) [[unlikely]] return nullptr;

        return &storage_[handle.index];
    }

private:
    std::array<T, N> storage_{};
    std::array<uint32_t, N> generations_{};
    std::array<uint32_t, N> free_list_{};
    uint32_t free_top_{0};
};

}  // namespace hft
