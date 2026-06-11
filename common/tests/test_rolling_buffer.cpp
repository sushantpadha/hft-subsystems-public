#include <gtest/gtest.h>

#include "hft/rolling_buffer.hpp"

namespace hft {

TEST(RollingBuffer, CapacityMatchesTemplate) {
    EXPECT_EQ((RollingBuffer<int64_t, 16>::capacity()), 16u);
}

TEST(RollingBuffer, WarmUpAveragesOverFillCountNotCapacity) {
    RollingBuffer<int64_t, 8> buf;
    buf.update(10);
    buf.update(20);
    EXPECT_FALSE(buf.full());
    EXPECT_EQ(buf.avg(), 15);
}

TEST(RollingBuffer, FullAfterCapacityUpdates) {
    RollingBuffer<int64_t, 4> buf;
    for (int i = 0; i < 4; ++i) {
        EXPECT_FALSE(buf.full());
        buf.update(1);
    }
    EXPECT_TRUE(buf.full());
}

TEST(RollingBuffer, WrapEvictsOldestValue) {
    RollingBuffer<int64_t, 4> buf;
    for (int64_t v : {1, 2, 3, 4}) buf.update(v);
    EXPECT_EQ(buf.avg(), 2);  // (1+2+3+4)/4 = 2 (integer division)

    buf.update(5);  // evicts 1 -> window {2,3,4,5}
    EXPECT_EQ(buf.avg(), 3);  // 14/4 = 3 (integer division)
}

TEST(RollingBuffer, NoDriftAfterManyWraps) {
    RollingBuffer<int64_t, 8> buf;
    // Exact running sums: after any number of wraps a constant series
    // must produce exactly that constant.
    for (int i = 0; i < 10'000; ++i) buf.update(1'000'000);
    EXPECT_EQ(buf.avg(), 1'000'000);
    EXPECT_EQ(buf.stddev(), 0);
}

TEST(RollingBuffer, StddevOfAlternatingSeries) {
    RollingBuffer<int64_t, 4> buf;
    // Window {90, 110, 90, 110}: mean 100, variance 100, stddev 10.
    for (int64_t v : {90, 110, 90, 110}) buf.update(v);
    EXPECT_EQ(buf.avg(), 100);
    EXPECT_EQ(buf.stddev(), 10);
}

}  // namespace hft
