#include <gtest/gtest.h>

#include "hft/spsc_ring_buffer.hpp"

namespace hft {

TEST(SpscRingBuffer, CapacityMatchesTemplate) {
    EXPECT_EQ((SpscRingBuffer<int, 16>::capacity()), 16u);
}

// TODO(students): PreservesFifoOrder, BlocksWhenFull, ...

}  // namespace hft
