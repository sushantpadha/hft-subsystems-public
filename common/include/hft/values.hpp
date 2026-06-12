#pragma once

#include <cstddef>
#include <cstdint>

namespace hft {
    inline constexpr size_t MAX_VENUES  = 8;
    inline constexpr size_t MAX_SYMBOLS = 64;   // per-venue symbol universe for SE context
    inline constexpr size_t MAX_BOOKS   = MAX_VENUES * MAX_SYMBOLS;

    // Flat index into a [MAX_VENUES][MAX_SYMBOLS] array.
    inline constexpr uint32_t book_index(uint8_t vid, uint16_t sid) noexcept {
        return uint32_t(vid) * MAX_SYMBOLS + sid;
    }
} // namespace hft
