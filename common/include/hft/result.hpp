#pragma once

#include <string_view>
#include <variant>

namespace hft {

struct Error {
    std::string_view message{};
};

// Minimal Result<T, E>. Students may replace with std::expected when toolchains allow.
template <typename T>
class Result {
public:
    constexpr Result(T value) : payload_{std::move(value)} {}
    constexpr Result(Error err) : payload_{err} {}

    constexpr bool ok() const noexcept { return std::holds_alternative<T>(payload_); }
    constexpr const T& value() const { return std::get<T>(payload_); }
    constexpr const Error& error() const { return std::get<Error>(payload_); }

private:
    std::variant<T, Error> payload_;
};

}  // namespace hft
