#pragma once
#include <cstdint>
#include <cstring>
#include <bit>

namespace hft::common {

    // All multi-byte integers on ITCH/OUCH are in big-endian (network byte order).
    // Modern x86_64 and ARM (Apple Silicon / Graviton) are little-endian.
    // So we need to perform byte swapping.
    
    // 16-bit Swap
    inline uint16_t swap16(uint16_t val) {
#if defined(__cpp_lib_byteswap)
        return std::byteswap(val);
#else
        return __builtin_bswap16(val);
#endif
    }

    // 32-bit Swap
    inline uint32_t swap32(uint32_t val) {
#if defined(__cpp_lib_byteswap)
        return std::byteswap(val);
#else
        return __builtin_bswap32(val);
#endif
    }

    // 64-bit Swap
    inline uint64_t swap64(uint64_t val) {
#if defined(__cpp_lib_byteswap)
        return std::byteswap(val);
#else
        return __builtin_bswap64(val);
#endif
    }

    // Typed big-endian load/store from/to an unaligned byte pointer.
    // Use these in the codec to read individual fields without UB.
    template<typename T> inline T    load_be(const std::byte* p) noexcept;
    template<typename T> inline void store_be(std::byte* p, T v) noexcept;

    template<> inline uint16_t load_be<uint16_t>(const std::byte* p) noexcept {
        uint16_t v{}; std::memcpy(&v, p, 2); return swap16(v);
    }
    template<> inline uint32_t load_be<uint32_t>(const std::byte* p) noexcept {
        uint32_t v{}; std::memcpy(&v, p, 4); return swap32(v);
    }
    template<> inline uint64_t load_be<uint64_t>(const std::byte* p) noexcept {
        uint64_t v{}; std::memcpy(&v, p, 8); return swap64(v);
    }
    template<> inline void store_be<uint16_t>(std::byte* p, uint16_t v) noexcept {
        v = swap16(v); std::memcpy(p, &v, 2);
    }
    template<> inline void store_be<uint32_t>(std::byte* p, uint32_t v) noexcept {
        v = swap32(v); std::memcpy(p, &v, 4);
    }
    template<> inline void store_be<uint64_t>(std::byte* p, uint64_t v) noexcept {
        v = swap64(v); std::memcpy(p, &v, 8);
    }

    // NASDAQ ITCH uses 48-bit (6-byte) timestamps.
    // We represent them as uint8_t[6] in the packed struct to avoid padding.
    // This helper parses them into a standard 64-bit nanosecond integer.
    inline uint64_t parse_48_bit_ts(const uint8_t* bytes) {
        return (static_cast<uint64_t>(bytes[0]) << 40) |
               (static_cast<uint64_t>(bytes[1]) << 32) |
               (static_cast<uint64_t>(bytes[2]) << 24) |
               (static_cast<uint64_t>(bytes[3]) << 16) |
               (static_cast<uint64_t>(bytes[4]) << 8)  |
               (static_cast<uint64_t>(bytes[5]));
    }

    inline void store_48_bit_ts(uint8_t out[6], uint64_t ns) {
        out[0] = static_cast<uint8_t>(ns >> 40);
        out[1] = static_cast<uint8_t>(ns >> 32);
        out[2] = static_cast<uint8_t>(ns >> 24);
        out[3] = static_cast<uint8_t>(ns >> 16);
        out[4] = static_cast<uint8_t>(ns >>  8);
        out[5] = static_cast<uint8_t>(ns >>  0);
    }
}
