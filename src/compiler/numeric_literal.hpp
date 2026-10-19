#pragma once

/**
 * @file numeric_literal.hpp
 * @brief 编译管线中不经过 double 的数值字面量载荷
 */

#include "common/lua_types.hpp"

namespace luax::core {

/**
 * @brief 仅表示正字面量 2^63 的中间哨兵。
 *
 * 正的 2^63 不能由 int64_t 表示，因此最终是 number；但源码
 * `-9223372036854775808` 必须在一元负号折叠前保留其精确幅值，才能生成
 * INT64_MIN integer，而不是先舍入为 double。
 */
struct IntegerMinMagnitudeLiteral {
    friend constexpr bool operator==(IntegerMinMagnitudeLiteral, IntegerMinMagnitudeLiteral) noexcept = default;
};

template <typename... Visitors> struct NumericLiteralVisitor : Visitors... {
    using Visitors::operator()...;
};

template <typename... Visitors> NumericLiteralVisitor(Visitors...) -> NumericLiteralVisitor<Visitors...>;

/**
 * @brief lexer 到 AST 之间的数值字面量载荷。
 *
 * 带小数点或指数的词素使用 LuaNumber；可由 int64_t 表示的整数字面量使用
 * LuaInteger；正 2^63 使用专用中间哨兵以支持 INT64_MIN 源码表示。
 */
using NumericLiteral = Var<LuaNumber, LuaInteger, IntegerMinMagnitudeLiteral>;

} // 命名空间 luax::core
