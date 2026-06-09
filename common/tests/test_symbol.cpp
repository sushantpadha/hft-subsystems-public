#include <gtest/gtest.h>

#include <cstring>

#include "hft/symbol.hpp"

namespace hft {

TEST(Symbol, MakeSymbolIsSpacePaddedLikeItchWire) {
    const Symbol sym = make_symbol("AAPL");

    // Must compare equal to a symbol memcpy'd straight off the wire
    // (ITCH 5.0 stock field is right-padded with spaces).
    Symbol wire{};
    std::memcpy(wire.data(), "AAPL    ", wire.size());
    EXPECT_EQ(sym, wire);
}

TEST(Symbol, ToStringViewTrimsPadding) {
    EXPECT_EQ(to_string_view(make_symbol("ABC")), "ABC");
    EXPECT_EQ(to_string_view(Symbol{}), "");
}

TEST(Symbol, RoundTripsThroughStringView) {
    EXPECT_EQ(to_string_view(make_symbol("XYZ")), "XYZ");
    EXPECT_EQ(make_symbol(to_string_view(make_symbol("XYZ"))), make_symbol("XYZ"));
}

TEST(SymbolTable, InternAssignsDenseIdsFromZero) {
    SymbolTable table;
    EXPECT_EQ(table.intern("ABC"), 0u);
    EXPECT_EQ(table.intern("XYZ"), 1u);
    EXPECT_EQ(table.size(), 2u);
}

TEST(SymbolTable, InternIsIdempotent) {
    SymbolTable table;
    const SymbolId id = table.intern("ABC");
    EXPECT_EQ(table.intern("ABC"), id);
    EXPECT_EQ(table.intern(make_symbol("ABC")), id);
    EXPECT_EQ(table.size(), 1u);
}

TEST(SymbolTable, LookupUnknownReturnsInvalid) {
    SymbolTable table;
    table.intern("ABC");
    EXPECT_EQ(table.lookup(make_symbol("NOPE")), INVALID_SYMBOL_ID);
}

TEST(SymbolTable, LookupMatchesWireSymbol) {
    SymbolTable table;
    const SymbolId id = table.intern("MOM");

    Symbol wire{};
    std::memcpy(wire.data(), "MOM     ", wire.size());
    EXPECT_EQ(table.lookup(wire), id);
}

TEST(SymbolTable, NameReversesIntern) {
    SymbolTable table;
    const SymbolId id = table.intern("REV");
    EXPECT_EQ(to_string_view(table.name(id)), "REV");
}

}  // namespace hft
