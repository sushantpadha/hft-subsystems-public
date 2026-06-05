#include <gtest/gtest.h>

#include "hft/fixed_vector.hpp"

namespace hft {

TEST(FixedVector, StartsEmpty) {
    FixedVector<int, 4> v;
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(v.size(), 0u);
    EXPECT_EQ((FixedVector<int, 4>::capacity()), 4u);
}

// TODO(students): PushBackDoesNotAllocate, EraseUnstableMaintainsValidElements, ...

}  // namespace hft
