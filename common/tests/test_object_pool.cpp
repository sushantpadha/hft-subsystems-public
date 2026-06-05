#include <gtest/gtest.h>

#include "hft/object_pool.hpp"

namespace hft {

TEST(ObjectPool, CapacityMatchesTemplate) {
    EXPECT_EQ((ObjectPool<int, 8>::capacity()), 8u);
}

// TODO(students): ReusesReleasedSlot, StaleHandleRejected, ...

}  // namespace hft
