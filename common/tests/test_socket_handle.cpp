#include <gtest/gtest.h>

#include <type_traits>

#include "hft/socket_handle.hpp"

namespace hft {

static_assert(!std::is_copy_constructible_v<SocketHandle>);
static_assert(!std::is_copy_assignable_v<SocketHandle>);
static_assert(std::is_move_constructible_v<SocketHandle>);
static_assert(std::is_move_assignable_v<SocketHandle>);

TEST(SocketHandle, DefaultIsInvalid) {
    SocketHandle h;
    EXPECT_FALSE(h.is_valid());
}

}  // namespace hft
