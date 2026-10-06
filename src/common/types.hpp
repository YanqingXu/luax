/**
 * @file types.hpp
 * @brief Lua解释器基础类型定义
 *
 * 详细说明：
 * 本文件定义了Lua解释器中使用的所有基础类型、类型别名和前向声明。
 * 采用现代 C++17 标准，使用标准库类型和智能指针，确保类型安全和内存安全。
 *
 * 设计理念：
 * - 类型安全：使用强类型和类型别名，避免隐式转换
 * - 现代 C++：充分利用 C++17/20 的变体、可选值和字符串视图等特性
 * - 可读性：清晰的命名和完整的注释
 * - 可维护性：统一的类型定义，便于修改和扩展
 * @author Lua C++ 实现团队
 * @version 0.1.0
 * @date 2025-11-11
 * @since C++17
 */

#pragma once

// =====================================================================
// 标准库头文件
// =====================================================================

// 基础类型
#include <cstdint> // 固定宽度整数类型
#include <cstddef> // size_t, ptrdiff_t
#include <climits> // 整数限制
#include <array>
#include <charconv>
#include <concepts>
#include <limits>

// 字符串和容器
#include <string>        // std::string
#include <string_view>   // std::string_view (C++17)
#include <sstream>       // std::basic_ostringstream
#include <vector>        // std::vector
#include <unordered_map> // std::unordered_map
#include <unordered_set> // std::unordered_set
#include <map>
#include <set>

// 智能指针和内存管理
#include <memory> // std::shared_ptr, std::unique_ptr

// 现代C++特性
#include <variant>    // std::variant (C++17)
#include <optional>   // std::optional (C++17)
#include <expected>
#include <functional> // std::function

// 并发支持（可选）
#include <atomic> // std::atomic
#include <mutex>  // std::mutex

// 异常处理
#include <stdexcept> // std::runtime_error

// 工具
#include <utility> // std::forward, std::move
#include <type_traits>

#include <luax/Types.hpp>

#include "runtime/lua_allocator.hpp"

// =====================================================================
// 命名空间定义
// =====================================================================

/**
 * @namespace Lua
 * @brief Lua解释器的顶层命名空间
 *
 * 所有Lua解释器相关的类、函数、常量都定义在此命名空间中，
 * 避免与其他库的命名冲突。
 */
namespace Lua {

// =====================================================================
// 基础整数类型别名
// =====================================================================

/**
 * @name 有符号整数类型
 * @brief 固定宽度的有符号整数类型别名
 * @{
 */
/** @brief 8位有符号整数 (-128 到 127) */
using i8 = int8_t;
/** @brief 16位有符号整数 (-32,768 到 32,767) */
using i16 = int16_t;
/** @brief 32位有符号整数 (-2^31 到 2^31-1) */
using i32 = int32_t;
/** @brief 64位有符号整数 (-2^63 到 2^63-1) */
using i64 = luax::i64;
/** @} */

/**
 * @name 无符号整数类型
 * @brief 固定宽度的无符号整数类型别名
 * @{
 */
/** @brief 8位无符号整数 (0 到 255) */
using u8 = luax::u8;
/** @brief 16位无符号整数 (0 到 65,535) */
using u16 = luax::u16;
/** @brief 32位无符号整数 (0 到 2^32-1) */
using u32 = luax::u32;
/** @brief 64位无符号整数 (0 到 2^64-1) */
using u64 = luax::u64;
/** @} */

// =====================================================================
// 浮点类型别名
// =====================================================================

/**
 * @name 浮点数类型
 * @brief 浮点数类型别名
 * @{
 */
/** @brief 32位单精度浮点数 (IEEE 754) */
using f32 = float;
/** @brief 64位双精度浮点数 (IEEE 754) */
using f64 = luax::f64;
/** @} */

// =====================================================================
// 大小和差值类型
// =====================================================================

/**
 * @name 大小和差值类型
 * @brief 用于表示大小和指针差值的类型
 * @{
 */
/** @brief 无符号大小类型，用于数组索引和大小 */
using usize = luax::usize;
/** @brief 有符号差值类型，用于指针运算 */
using isize = ptrdiff_t;
/** @} */

// =====================================================================
// 字符串类型别名
// =====================================================================

/**
 * @name 字符串类型
 * @brief 字符串和字符串视图类型别名
 * @{
 */
using CharPtr = luax::CharPtr;
/** @brief 标准字符串类型 */
using Str = std::basic_string<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>;
/** @brief 输出缓冲区由当前 allocation scope 拥有的字符串流。 */
using LuaOStringStream =
    std::basic_ostringstream<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>;
/** @brief 字符串视图类型 (C++17)，高效的只读字符串引用 */
using StrView = luax::StrView;

/** @brief 将任意连续字符范围复制到当前 allocation scope 拥有的字符串。 */
template <typename Text>
[[nodiscard]] inline Str makeStr(const Text& text) {
    return Str(text.begin(), text.end());
}

/** @brief 以无默认 heap 临时值的方式生成十进制整数文本。 */
template <std::integral Integer>
    requires (!std::same_as<std::remove_cv_t<Integer>, bool>)
[[nodiscard]] inline Str integerToStr(Integer value) {
    std::array<char, static_cast<usize>(std::numeric_limits<Integer>::digits10) + 4> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (converted.ec != std::errc{}) {
        throw std::bad_alloc();
    }
    return Str(buffer.data(), converted.ptr);
}
/** @} */

// =====================================================================
// 容器模板别名
// =====================================================================

/**
 * @name 容器模板
 * @brief 标准容器的模板别名
 * @{
 */

/**
 * @brief 动态数组容器
 */
template <typename T>
using Vec = std::vector<T, LuaSnapshotStdAllocator<T>>;

/**
 * @brief 哈希映射容器
 */
template <typename K, typename V, typename Hash = std::hash<K>, typename KeyEqual = std::equal_to<K>>
using HashMap = std::unordered_map<K, V, Hash, KeyEqual,
                                   LuaSnapshotStdAllocator<std::pair<const K, V>>>;

/**
 * @brief 哈希集合容器
 */
template <typename T>
using HashSet = std::unordered_set<T, std::hash<T>, std::equal_to<T>, LuaSnapshotStdAllocator<T>>;

/** @} */


template <typename T, usize N>
using Arr = luax::Arr<T, N>;

template <typename T, typename E>
using Expect = luax::Expect<T, E>;

template <typename T>
using Unexpect = luax::Unexpect<T>;

/** @brief 捕获当前 allocator 快照的有序映射。 */
template <typename K, typename V>
using Map = std::map<K, V, std::less<K>, LuaSnapshotStdAllocator<std::pair<const K, V>>>;

/** @brief 捕获当前 allocator 快照的有序集合。 */
template <typename T>
using Set = std::set<T, std::less<T>, LuaSnapshotStdAllocator<T>>;

// =====================================================================
// 现代C++类型工具
// =====================================================================

/**
 * @name 现代C++类型工具
 * @brief C++17/20特性的类型别名
 * @{
 */

/**
 * @brief 变体类型（类型安全的union）
 */
template <typename... Types>
using Var = luax::Var<Types...>;

/**
 * @brief 可选类型（可能不存在的值）
 */
template <typename T>
using Opt = luax::Opt<T>;

/** @} */

// =====================================================================
// 智能指针别名
// =====================================================================

/**
 * @name 智能指针类型
 * @brief 智能指针的类型别名
 * @{
 */

/**
 * @brief 共享指针（引用计数）
 */
template <typename T>
using Ptr = luax::Ptr<T>;

/**
 * @brief 弱引用指针
 */
template <typename T>
using WPtr = std::weak_ptr<T>;

/**
 * @brief 捕获创建时 Lua allocator 快照的独占指针。
 */
template <typename T>
using UPtr = LuaOwnedPtr<T>;

/** @} */

// =====================================================================
// 智能指针工厂函数
// =====================================================================

/**
 * @name 智能指针工厂函数
 * @brief 创建智能指针的便捷函数
 * @{
 */

/**
 * @brief 创建共享指针
 * @tparam T 对象类型
 * @tparam Args 构造函数参数类型
 * @param args 构造函数参数
 * @return 指向新对象的共享指针
 */
template <typename T, typename... Args>
inline Ptr<T> makePtr(Args&&... args) {
    return std::allocate_shared<T>(LuaSnapshotStdAllocator<T>(currentLuaAllocator()), std::forward<Args>(args)...);
}

/** @} */

// =====================================================================
// 并发类型别名（可选）
// =====================================================================

/**
 * @name 并发类型
 * @brief 线程安全相关的类型别名
 * @{
 */

/**
 * @brief 原子类型
 */
template <typename T>
using Atom = std::atomic<T>;

/**
 * @brief 互斥锁
 */
using Mtx = std::mutex;

/**
 * @brief 作用域锁
 */
template <typename T>
using SLock = std::scoped_lock<T>;

/** @} */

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

} // namespace Lua
