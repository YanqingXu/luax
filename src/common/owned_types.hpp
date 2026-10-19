/**
 * @file owned_types.hpp
 * @brief 捕获内核分配器快照的拥有型容器和辅助函数。
 */

#pragma once

#include <luax/Types.hpp>

#include "runtime/lua_allocator.hpp"

#include <charconv>
#include <concepts>
#include <limits>
#include <sstream>
#include <type_traits>
#include <utility>

namespace luax::core {

// 公共短名保持标准分配策略；Owned 类型捕获创建时的内核分配器快照。
using OwnedStr = std::basic_string<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>;
using LuaOStringStream =
    std::basic_ostringstream<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>;

template <typename T>
using OwnedVec = luax::Vec<T, LuaSnapshotStdAllocator<T>>;

template <typename K, typename V, typename Hash = std::hash<K>, typename KeyEqual = std::equal_to<K>>
using OwnedHashMap = luax::HashMap<K, V, Hash, KeyEqual,
                                   LuaSnapshotStdAllocator<std::pair<const K, V>>>;

template <typename T>
using OwnedHashSet = luax::HashSet<T, std::hash<T>, std::equal_to<T>, LuaSnapshotStdAllocator<T>>;

template <typename K, typename V>
using OwnedMap = luax::Map<K, V, std::less<K>, LuaSnapshotStdAllocator<std::pair<const K, V>>>;

template <typename T>
using OwnedSet = luax::Set<T, std::less<T>, LuaSnapshotStdAllocator<T>>;

/** @brief 将连续字符范围复制到当前分配作用域拥有的字符串。 */
template <typename Text>
[[nodiscard]] inline OwnedStr makeStr(const Text& text) {
    return OwnedStr(text.begin(), text.end());
}

/** @brief 直接在当前分配作用域中生成十进制整数文本。 */
template <std::integral Integer>
    requires (!std::same_as<std::remove_cv_t<Integer>, bool>)
[[nodiscard]] inline OwnedStr integerToStr(Integer value) {
    luax::Arr<char, static_cast<usize>(std::numeric_limits<Integer>::digits10) + 4> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (converted.ec != std::errc{}) {
        throw std::bad_alloc();
    }
    return OwnedStr(buffer.data(), converted.ptr);
}

/** @brief 对象和共享控制块均使用创建时的分配器快照。 */
template <typename T, typename... Args>
inline Ptr<T> makePtr(Args&&... args) {
    return std::allocate_shared<T>(LuaSnapshotStdAllocator<T>(currentLuaAllocator()), std::forward<Args>(args)...);
}

} // namespace luax::core
