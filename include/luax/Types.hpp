#pragma once

#ifndef __cplusplus
#error "LUAX_REQUIRES_CPP: Luax public headers require a C++ compiler."
#else

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace luax {

// 精确的标准库类型别名，不依赖运行时；拥有型类型保留标准分配器与删除器。
using usize = std::size_t;
using isize = std::ptrdiff_t;
using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using f32 = float;
using f64 = double;
using CharPtr = const char*;
using Str = std::string;
using StrView = std::string_view;

template <typename T, typename Allocator = std::allocator<T>>
using Vec = std::vector<T, Allocator>;

template <typename K, typename V, typename Hash = std::hash<K>, typename KeyEqual = std::equal_to<K>,
          typename Allocator = std::allocator<std::pair<const K, V>>>
using HashMap = std::unordered_map<K, V, Hash, KeyEqual, Allocator>;

template <typename T, typename Hash = std::hash<T>, typename KeyEqual = std::equal_to<T>,
          typename Allocator = std::allocator<T>>
using HashSet = std::unordered_set<T, Hash, KeyEqual, Allocator>;

template <typename K, typename V, typename Compare = std::less<K>,
          typename Allocator = std::allocator<std::pair<const K, V>>>
using Map = std::map<K, V, Compare, Allocator>;

template <typename T, typename Compare = std::less<T>, typename Allocator = std::allocator<T>>
using Set = std::set<T, Compare, Allocator>;

template <typename T>
using Opt = std::optional<T>;

template <typename T, usize N>
using Arr = std::array<T, N>;

// 非拥有视图；底层存储在使用期间必须保持有效，默认动态长度。
template <typename T, usize N = std::dynamic_extent>
using Span = std::span<T, N>;

template <typename T>
using Ptr = std::shared_ptr<T>;

template <typename T>
using WPtr = std::weak_ptr<T>;

template <typename T, typename Deleter = std::default_delete<T>>
using UPtr = std::unique_ptr<T, Deleter>;

// 可复制的标准函数对象；接受仅移动回调的接口仍使用各自的回调类型。
template <typename Signature>
using Func = std::function<Signature>;

template <typename... Types>
using Var = std::variant<Types...>;

template <typename T, typename E>
using Expect = std::expected<T, E>;

template <typename E>
using Unexpect = std::unexpected<E>;

template <typename T>
using Atom = std::atomic<T>;

using Mtx = std::mutex;

template <typename... Mutexes>
using SLock = std::scoped_lock<Mutexes...>;

} // 命名空间 luax

#endif // __cplusplus
