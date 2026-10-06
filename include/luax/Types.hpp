#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>

namespace luax {

// Exact standard type aliases; no runtime or allocator dependency.
using usize = std::size_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using f64 = double;
using CharPtr = const char*;
using StrView = std::string_view;

template <typename T>
using Opt = std::optional<T>;

template <typename T, usize N>
using Arr = std::array<T, N>;

template <typename T>
using Ptr = std::shared_ptr<T>;

template <typename... Types>
using Var = std::variant<Types...>;

template <typename T, typename E>
using Expect = std::expected<T, E>;

template <typename E>
using Unexpect = std::unexpected<E>;

} // namespace luax
