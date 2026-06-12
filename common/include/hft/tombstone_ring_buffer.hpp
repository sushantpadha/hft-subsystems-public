#pragma once

#include <array>
#include <utility>
#include <cstddef>

namespace hft {

template<typename T, std::size_t N>
class TombstoneRingBuffer {
public:
    constexpr TombstoneRingBuffer = default;
    
    constexpr std::size_t push(const T& value) {
        if (size == N) return -1;
        while (data[insert_pos].first) increment();
        data[insert_pos].first = true;
        data[insert_pos].second = value;
        size++;
        return insert_pos++;
    }

    constexpr bool pop(std::size_t ind) {
        if (size == 0) return false;
        if (!data[ind].first) return false;
        data[ind].first = false;
        size--;
        return true;
    }

    constexpr T& at(std::size_t ind) {
        return data[ind].second;
    }

private:
    std::array<pair<bool,T>, N> data{}; 
    std::size_t size{0};
    std::size_t insert_pos{0};

    constexpr void increment() {
        if (++insert_pos == N) insert_pos = 0;
    }
};


}