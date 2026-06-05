#include <gtest/gtest.h>

#include "hft/types.hpp"

namespace hft {

TEST(Types, PriceComparesByTicks) {
    EXPECT_LT(Price{1}, Price{2});
    EXPECT_EQ(Price{5}, Price{5});
}

TEST(Types, SideEnumIsByteSized) {
    static_assert(sizeof(Side) == 1);
    SUCCEED();
}

}  // namespace hft
