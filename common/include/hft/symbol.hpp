#pragma once

#include <array>
#include <bit>
#include <cassert>
#include <cstdint>
#include <string_view>

#include "hft/types.hpp"
#include "hft/values.hpp"

namespace hft {

constexpr Symbol make_symbol(std::string_view sv) noexcept {
    Symbol out{};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = i < sv.size() ? sv[i] : ' ';
    return out;
}

constexpr std::string_view to_string_view(const Symbol& s) noexcept {
    std::size_t len = s.size();
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\0')) --len;
    return {s.data(), len};
}

// ! sentinel
inline constexpr SymbolId INVALID_SYMBOL_ID = SymbolId{0xFFFF};

class SymbolTable {
public:
    SymbolTable() = default;

    SymbolId intern(const Symbol& sym) noexcept {
        const SymbolId existing = lookup(sym);
        if (existing != INVALID_SYMBOL_ID) return existing;
        assert(size_ < MAX_SYMBOLS && "symbol universe exceeds MAX_SYMBOLS");
        keys_[size_] = std::bit_cast<uint64_t>(sym);
        symbols_[size_] = sym;
        return static_cast<SymbolId>(size_++);
    }

    SymbolId intern(std::string_view sv) noexcept { return intern(make_symbol(sv)); }

    SymbolId lookup(const Symbol& sym) const noexcept {
        const uint64_t key = std::bit_cast<uint64_t>(sym);
        for (std::size_t i = 0; i < size_; ++i)
            if (keys_[i] == key) return static_cast<SymbolId>(i);
        return INVALID_SYMBOL_ID;
    }

    const Symbol& name(SymbolId id) const noexcept {
        assert(id < size_);
        return symbols_[id];
    }

    std::size_t size() const noexcept { return size_; }

private:
    std::array<uint64_t, MAX_SYMBOLS> keys_{};
    std::array<Symbol, MAX_SYMBOLS> symbols_{};
    std::size_t size_{0};
};

}  // namespace hft
