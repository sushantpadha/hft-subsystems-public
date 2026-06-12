#include <gtest/gtest.h>

#include "hft/order_token.hpp"

#include <string_view>

namespace hft {

static std::string_view sv(const OrderToken& t) {
    return std::string_view(t.data(), t.size());
}

TEST(OrderToken, LayoutIsFirmPrefixPlusCounter) {
    const OrderToken t = make_order_token(7, 100000);
    EXPECT_EQ(t.size(), 14u);
    EXPECT_EQ(sv(t), "07000000100000");  // 2-digit firm + 12-digit counter
}

TEST(OrderToken, RoundTripsFirmAndId) {
    for (uint8_t firm : {uint8_t{0}, uint8_t{1}, uint8_t{42}, uint8_t{99}}) {
        for (uint64_t id : {uint64_t{0}, uint64_t{1}, uint64_t{100000},
                            ORDER_TOKEN_MAX_COUNT}) {
            const OrderToken t = make_order_token(firm, id);
            EXPECT_EQ(token_firm_id(t), firm) << "id=" << id;
            EXPECT_EQ(token_order_id(t), id) << "firm=" << (int)firm;
        }
    }
}

TEST(OrderToken, DifferentFirmsSameCounterDoNotCollide) {
    EXPECT_NE(sv(make_order_token(1, 100000)), sv(make_order_token(2, 100000)));
}

TEST(OrderToken, FirmIdClampsByModulo) {
    // 100 wraps to 00 — callers should keep firm ids in [0,99].
    EXPECT_EQ(token_firm_id(make_order_token(100, 5)), 0);
    EXPECT_EQ(token_firm_id(make_order_token(101, 5)), 1);
}

TEST(OrderToken, StripFirmPrefixRecoversOriginalUnprefixedForm) {
    // Original un-prefixed wire form was "%014llu" of the order id.
    EXPECT_EQ(sv(strip_firm_prefix(make_order_token(7, 100000))), "00000000100000");
    EXPECT_EQ(sv(strip_firm_prefix(make_order_token(42, 1))),     "00000000000001");
    // Same order id, any firm -> identical stripped token.
    EXPECT_EQ(sv(strip_firm_prefix(make_order_token(1, 555))),
              sv(strip_firm_prefix(make_order_token(2, 555))));
    // Stripped token still decodes to the same id.
    EXPECT_EQ(token_order_id(strip_firm_prefix(make_order_token(9, 100000))), 100000u);
}

TEST(OrderToken, CounterWrapsAtTwelveDigits) {
    const OrderToken t = make_order_token(3, ORDER_TOKEN_MAX_COUNT + 1);  // 1e12 -> 0
    EXPECT_EQ(token_order_id(t), 0u);
    EXPECT_EQ(token_firm_id(t), 3);
}

}  // namespace hft
