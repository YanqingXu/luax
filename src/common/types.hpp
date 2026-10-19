/**
 * @file types.hpp
 * @brief 解释器内核的分配器类型、运行时类型和前向声明。
 *
 * 通用短类型统一定义在 <luax/Types.hpp>；luax::core 通过父命名空间查找使用它们。
 * 本头仅补充分配器快照拥有的类型和内核专用定义，采用 C++23 标准。
 */

#pragma once

#include <luax/Types.hpp>

#include "runtime/lua_allocator.hpp"

#include <charconv>
#include <climits>
#include <concepts>
#include <functional>
#include <limits>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>

namespace luax::core {

// 拥有型容器捕获创建时的分配器快照；它们与父命名空间的标准容器类型不同。
using Str = std::basic_string<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>;
using LuaOStringStream =
    std::basic_ostringstream<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>;

template <typename T>
using Vec = luax::Vec<T, LuaSnapshotStdAllocator<T>>;

template <typename K, typename V, typename Hash = std::hash<K>, typename KeyEqual = std::equal_to<K>>
using HashMap = luax::HashMap<K, V, Hash, KeyEqual,
                              LuaSnapshotStdAllocator<std::pair<const K, V>>>;

template <typename T>
using HashSet = luax::HashSet<T, std::hash<T>, std::equal_to<T>, LuaSnapshotStdAllocator<T>>;

template <typename K, typename V>
using Map = luax::Map<K, V, std::less<K>, LuaSnapshotStdAllocator<std::pair<const K, V>>>;

template <typename T>
using Set = luax::Set<T, std::less<T>, LuaSnapshotStdAllocator<T>>;

template <typename T>
using UPtr = LuaOwnedPtr<T>;

/** @brief 将连续字符范围复制到当前分配作用域拥有的字符串。 */
template <typename Text>
[[nodiscard]] inline Str makeStr(const Text& text) {
    return Str(text.begin(), text.end());
}

/** @brief 直接在当前分配作用域中生成十进制整数文本。 */
template <std::integral Integer>
    requires (!std::same_as<std::remove_cv_t<Integer>, bool>)
[[nodiscard]] inline Str integerToStr(Integer value) {
    luax::Arr<char, static_cast<usize>(std::numeric_limits<Integer>::digits10) + 4> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (converted.ec != std::errc{}) {
        throw std::bad_alloc();
    }
    return Str(buffer.data(), converted.ptr);
}

/** @brief 对象和共享控制块均使用创建时的分配器快照。 */
template <typename T, typename... Args>
inline Ptr<T> makePtr(Args&&... args) {
    return std::allocate_shared<T>(LuaSnapshotStdAllocator<T>(currentLuaAllocator()), std::forward<Args>(args)...);
}

// =====================================================================
// Lua特定类型定义
// =====================================================================

/**
 * @name Lua基本类型
 * @brief Lua语言的基本数据类型
 * @{
 */

/**
 * @brief Lua整数类型（64位有符号整数）
 */
using LuaInteger = i64;

/**
 * @brief Lua数字类型（64位双精度浮点数）
 */
using LuaNumber = f64;

/**
 * @brief Lua布尔类型
 */
using LuaBoolean = bool;

/** @brief 稳定、版本化的宿主领域标量类型标签。 */
struct TypeTag {
    u32 id = 0;
    u32 version = 0;

    friend constexpr bool operator==(const TypeTag&, const TypeTag&) noexcept = default;
};

/** @brief 不参与隐式数值运算的精确 uint64_t 宿主领域标量。 */
struct TaggedScalar {
    TypeTag type;
    u64 bits = 0;

    friend constexpr bool operator==(const TaggedScalar&, const TaggedScalar&) noexcept = default;
};

/** @} */

// =====================================================================
// Lua类型标签枚举
// =====================================================================

/**
 * @enum ValueType
 * @brief Lua值的类型标签
 *
 * 定义了Lua中所有可能的值类型。这些类型对应Lua 5.1.5中的类型系统。
 *
 * 对应关系：
 * - Nil          -> LUA_TNIL
 * - Boolean      -> LUA_TBOOLEAN
 * - LightUserdata -> LUA_TLIGHTUSERDATA
 * - Number       -> LUA_TNUMBER
 * - String       -> LUA_TSTRING
 * - Table        -> LUA_TTABLE
 * - Function     -> LUA_TFUNCTION
 * - Userdata     -> LUA_TUSERDATA
 * - Thread       -> LUA_TTHREAD
 */
enum class ValueType : u8 {
    /** @brief 空值类型 */
    Nil = 0,
    /** @brief 布尔类型 */
    Boolean = 1,
    /** @brief 轻量用户数据（C指针） */
    LightUserdata = 2,
    /** @brief 数字类型 */
    Number = 3,
    /** @brief 字符串类型 */
    String = 4,
    /** @brief 表类型 */
    Table = 5,
    /** @brief 函数类型 */
    Function = 6,
    /** @brief 完整用户数据 */
    Userdata = 7,
    /** @brief 线程（协程）类型 */
    Thread = 8,
    /** @brief 精确的 64 位有符号整数类型 */
    Integer = 9,
    /** @brief 稳定类型标签与完整 uint64_t 位模式组成的宿主领域标量 */
    TaggedScalar = 10
};

/**
 * @enum GCObjectType
 * @brief 垃圾回收对象的类型标签
 *
 * 定义了所有需要垃圾回收的对象类型，包括用户可见类型和内部类型。
 */
enum class GCObjectType : u8 {
    /** @brief 字符串对象 */
    String = 4,
    /** @brief 表对象 */
    Table = 5,
    /** @brief 函数对象 */
    Function = 6,
    /** @brief 用户数据对象 */
    Userdata = 7,
    /** @brief 线程对象 */
    Thread = 8,
    /** @brief 函数原型（内部类型） */
    Proto = 9,
    /** @brief 上值（内部类型） */
    Upval = 10,
};

/**
 * @enum GCColor
 * @brief 垃圾回收对象的颜色标记
 *
 * 三色标记算法中的颜色定义：
 * - 白色：未访问的对象，可能被回收
 * - 灰色：已访问但未扫描其引用的对象
 * - 黑色：已访问且已扫描所有引用的对象
 */
enum class GCColor : u8 {
    /** @brief 白色 - 未访问 */
    White = 0,
    /** @brief 灰色 - 已访问未扫描 */
    Gray = 1,
    /** @brief 黑色 - 已完全扫描 */
    Black = 2
};

// =====================================================================
// 前向声明
// =====================================================================

/**
 * @name 核心类前向声明
 * @brief 核心类的前向声明，避免循环依赖
 * @{
 */

/** @brief Lua值类型 */
class Value;
/** @brief 垃圾回收对象基类 */
class GCObject;
/** @brief 字符串对象 */
class GCString;
/** @brief 表对象 */
class Table;
/** @brief 函数对象 */
class Function;
/** @brief 用户数据对象 */
class Userdata;
/** @brief 线程对象 */
class Thread;
/** @brief 函数原型 */
class Proto;
/** @brief 上值 */
class Upval;

/** @brief Lua状态机 */
class LuaState;
/** @brief 全局状态 */
class GlobalState;
/** @brief 垃圾回收器 */
class GarbageCollector;
/** @brief 字符串驻留池 */
class StringPool;

/** @} */

} // 命名空间 luax::core
