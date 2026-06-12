#pragma once

// Firm-prefixed OUCH order tokens.
//
// OUCH carries a fixed 14-byte `user_order_token`. A single exchange serves
// many firms over separate TCP connections but keys all resting orders in one
// shared map by this token, so two firms using the same numeric counter would
// collide. We therefore reserve a leading per-firm prefix:
//
//     [FF][CCCCCCCCCCCC]   2-digit firm id  +  12-digit order counter
//     e.g. firm 7, order 100000  ->  "07000000100000"
//
// The firm id is assigned to each firm at startup (CLI). The token stays
// all-ASCII-digits and fixed-width, so any consumer that treats it as an opaque
// 14-byte key keeps working. Use token_order_id() to recover the original
// numeric handle when needed.

#include "hft/types.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace hft {

inline constexpr unsigned ORDER_TOKEN_FIRM_DIGITS  = 2;   // 00..99
inline constexpr unsigned ORDER_TOKEN_COUNT_DIGITS = 12;  // up to 1e12 - 1
static_assert(ORDER_TOKEN_FIRM_DIGITS + ORDER_TOKEN_COUNT_DIGITS == OrderToken{}.size(),
              "firm + counter digits must fill the 14-byte token exactly");

inline constexpr uint8_t  ORDER_TOKEN_MAX_FIRM_ID = 99;
inline constexpr uint64_t ORDER_TOKEN_MAX_COUNT   = 999'999'999'999ULL;  // 12 nines

// Build a firm-prefixed token. firm_id is clamped to [0,99] and id wraps at
// 1e12 so the result always fits the 14-byte field.
inline OrderToken make_order_token(uint8_t firm_id, uint64_t id) noexcept {
    char buf[ORDER_TOKEN_FIRM_DIGITS + ORDER_TOKEN_COUNT_DIGITS + 1];  // +1 for snprintf NUL
    std::snprintf(buf, sizeof(buf), "%02u%012llu",
                  static_cast<unsigned>(firm_id % (ORDER_TOKEN_MAX_FIRM_ID + 1)),
                  static_cast<unsigned long long>(id % (ORDER_TOKEN_MAX_COUNT + 1)));
    OrderToken token{};
    std::memcpy(token.data(), buf, token.size());  // drop the NUL, copy 14 bytes
    return token;
}

namespace detail {
// Parse `len` ASCII digits starting at offset. Non-digits contribute 0 — tokens
// produced by make_order_token() are always well-formed, this just stays safe.
inline uint64_t parse_digits(const OrderToken& t, unsigned offset, unsigned len) noexcept {
    uint64_t v = 0;
    for (unsigned i = 0; i < len; ++i) {
        const char c = t[offset + i];
        v = v * 10 + (c >= '0' && c <= '9' ? static_cast<uint64_t>(c - '0') : 0);
    }
    return v;
}
}  // namespace detail

// Firm id encoded in the prefix.
inline uint8_t token_firm_id(const OrderToken& t) noexcept {
    return static_cast<uint8_t>(
        detail::parse_digits(t, 0, ORDER_TOKEN_FIRM_DIGITS));
}

// Original numeric order handle, prefix stripped — the "normal" token.
inline uint64_t token_order_id(const OrderToken& t) noexcept {
    return detail::parse_digits(t, ORDER_TOKEN_FIRM_DIGITS, ORDER_TOKEN_COUNT_DIGITS);
}

// The un-prefixed token: the order id zero-padded across the full 14 bytes,
// i.e. the form a firm would have produced before prefixing ("%014llu"). Lets
// the wire boundary strip the prefix on inbound reports so nothing downstream
// needs to know prefixes exist.
inline OrderToken strip_firm_prefix(const OrderToken& t) noexcept {
    char buf[OrderToken{}.size() + 1];
    std::snprintf(buf, sizeof(buf), "%0*llu",
                  static_cast<int>(OrderToken{}.size()),
                  static_cast<unsigned long long>(token_order_id(t)));
    OrderToken out{};
    std::memcpy(out.data(), buf, out.size());
    return out;
}

}  // namespace hft
