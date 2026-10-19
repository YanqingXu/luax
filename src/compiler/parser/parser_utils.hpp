#pragma once

/**
 * @file parser_utils.hpp
 * @brief Lua语法分析器通用辅助函数
 *
 * 提供不依赖Parser对象状态的Token语义值访问等共享解析辅助能力。
 */

#include "token.hpp"

#include <variant>

namespace luax::core::ParserUtils {

[[nodiscard]] inline StrView tokenString(const Token& token) noexcept {
    if (std::holds_alternative<TokenString>(token.value)) {
        const TokenString& value = std::get<TokenString>(token.value);
        return StrView(value.data(), value.size());
    }
    if (std::holds_alternative<OwnedStr>(token.value)) {
        return std::get<OwnedStr>(token.value);
    }
    return StrView(token.lexeme.data(), token.lexeme.size());
}

} // 命名空间 luax::core::ParserUtils
