#pragma once

#include <string_view>

#include "hft/types.hpp"

namespace hft {

// TODO(students): provide right-space-padded conversion to/from std::string_view.
constexpr Symbol make_symbol(std::string_view) noexcept { return Symbol{}; }

constexpr std::string_view to_string_view(const Symbol&) noexcept { return {}; }

}  // namespace hft
