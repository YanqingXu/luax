#pragma once

/**
 * @file parser.hpp
 * @brief Luax语法分析器
 *
 * 解析常见 Lua 语法及 Luax 表达式，将词法单元流转换为抽象语法树。
 *
 * 核心功能：
 * - 递归下降解析
 * - 保留常见 Lua 语法机制
 * - 运算符优先级处理
 * - 详细的语法错误报告
 * - 生成完整的抽象语法树
 * 设计原则：
 * - 清晰的递归下降结构
 * - 每个语法规则对应一个解析函数
 * - 使用智能指针管理抽象语法树节点
 * - 完整的错误恢复机制
 */

#include "common/lua_error.hpp"
#include "common/lua_types.hpp"
#include "compiler/ast.hpp"
#include <expected>

namespace luax::core {

struct RuntimeServices;

/** @brief 语法分析错误后的恢复模式。 */
enum class ParseRecoveryMode { FailFast, StatementBoundary };

/** @brief 语法分析器的可配置选项。 */
struct ParserOptions {
    ParseRecoveryMode recoveryMode = ParseRecoveryMode::FailFast;
};

/**
 * @brief Luax语法分析器类
 *
 * 使用递归下降算法解析Luax源代码，生成抽象语法树。
 *
 * 特性：
 * - 常见Lua语法以及Luax整除运算符
 * - 正确的运算符优先级和结合性
 * - 详细的错误位置信息
 * - 统一的Luax字面量与表达式规则
 */
class Parser {
public:
    /**
     * @brief 构造函数
     * @param source 源代码字符串
     */
    explicit Parser(StrView source);

    /**
     * @brief 构造函数
     * @param source 源代码字符串
     * @param options 解析器配置
     */
    Parser(StrView source, ParserOptions options);

    /**
     * @brief 构造函数
     * @param source 源代码字符串
     * @param services 显式运行时服务集合（保留给后续词法/解析服务注入）
     */
    Parser(StrView source, RuntimeServices& services);

    /**
     * @brief 构造函数
     * @param source 源代码字符串
     * @param services 显式运行时服务集合（保留给后续词法/解析服务注入）
     * @param options 解析器配置
     */
    Parser(StrView source, RuntimeServices& services, ParserOptions options);

    ~Parser();

    Parser(const Parser&) = delete;
    Parser& operator=(const Parser&) = delete;
    Parser(Parser&&) noexcept;
    Parser& operator=(Parser&&) noexcept;

    /**
     * @brief 解析源代码，生成AST
     * @return Chunk对象（程序块）或 ParseError
     */
    [[nodiscard]] luax::Expect<Chunk, ParseError> parse();

    /**
     * @brief 返回本次解析中收集到的诊断信息。
     *
     * 默认 FailFast 模式下通常只包含第一个错误；StatementBoundary 模式会尝试继续
     * 解析后续语句并收集更多错误。
     */
    [[nodiscard]] const OwnedVec<ParseError>& diagnostics() const noexcept;

private:
    class Impl;
    LuaOwnedPtr<Impl> impl_;
};

} // 命名空间 luax::core
