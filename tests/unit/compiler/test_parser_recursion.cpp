/**
 * @file test_parser_recursion.cpp
 * @brief 测试Parser递归深度限制功能
 *
 * 验证 RecursionGuard RAII 类防止深度嵌套导致栈溢出
 */

#include "../framework/test_framework.hpp"
#include "compiler/parser/parser.hpp"
#include "runtime/runtime_services.hpp"
#include <iostream>
#include <string>
#include <sstream>

using luax::usize;
using namespace luax::core;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "Parser Recursion Depth";

std::string appendRepeated(std::string source, const char* suffix, int count) {
    for (int index = 0; index < count; ++index) {
        source += suffix;
    }
    return source;
}

void assertDepthRejected(TestSuite& suite, Parser& parser, const char* description) {
    auto parsed = parser.parse();
    ASSERT_FALSE(suite, parsed.has_value(), description);
    if (!parsed) {
        ASSERT_TRUE(suite, std::string(parsed.error().what()).find("too many syntax levels") != std::string::npos,
                    "depth rejection preserves the syntax-level diagnostic");
    }
}

void assertRootDepth(TestSuite& suite, Parser& parser, usize expectedDepth) {
    auto parsed = parser.parse();
    ASSERT_TRUE(suite, parsed.has_value(), "AST at the configured depth limit parses successfully");
    if (!parsed) {
        return;
    }
    ASSERT_EQ(suite, static_cast<usize>(1), parsed->statements.size(), "depth fixture has one root statement");
    if (parsed->statements.size() == 1) {
        ASSERT_EQ(suite, expectedDepth, parsed->statements.front()->getDepth(),
                  "root depth includes both expressions and statements");
    }
}

void testLeftAssociativeAstDepthBoundary(TestSuite& suite) {
    const std::string accepted = appendRepeated("return 1", "+1", 198);
    Parser boundary(accepted);
    auto parsed = boundary.parse();
    ASSERT_TRUE(suite, parsed.has_value(), "198 additions plus literal and return fit the 200-level AST limit");
    if (parsed) {
        ASSERT_EQ(suite, static_cast<usize>(1), parsed->statements.size(), "accepted chain retains its return statement");
    }
    if (parsed && parsed->statements.size() == 1) {
        const Stmt& statement = *parsed->statements.front();
        ASSERT_EQ(suite, static_cast<usize>(200), statement.getDepth(), "return contributes one AST level");
        const ReturnStmt* returned = std::get_if<ReturnStmt>(&statement.variant);
        ASSERT_TRUE(suite, returned != nullptr && returned->values.size() == 1,
                    "accepted depth fixture preserves its return expression");
        if (returned != nullptr && returned->values.size() == 1) {
            ASSERT_EQ(suite, static_cast<usize>(199), returned->values.front()->getDepth(),
                      "left associative expression depth includes its literal");
        }
    }

    const std::string rejected = appendRepeated("return 1", "+1", 199);
    Parser beyondBoundary(rejected);
    assertDepthRejected(suite, beyondBoundary, "return makes 199 additions exceed the 200-level AST limit");
}

void testConfiguredAstDepthLimit(TestSuite& suite) {
    EngineContext context;
    context.compilationPolicy().maxNesting = 16;
    RuntimeServices services = context.services();
    const std::string accepted = appendRepeated("return 1", "+1", 14);
    Parser boundary(accepted, services);
    assertRootDepth(suite, boundary, 16);

    const std::string rejected = appendRepeated("return 1", "+1", 15);
    Parser beyondBoundary(rejected, services);
    assertDepthRejected(suite, beyondBoundary, "a lower maxNesting also bounds iterative expression growth");

    context.compilationPolicy().maxNesting = 1'000;
    const std::string beyondHardLimit = appendRepeated("return 1", "+1", 199);
    Parser hardLimit(beyondHardLimit, services);
    assertDepthRejected(suite, hardLimit, "raising maxNesting does not bypass the 200-level AST safety limit");
}

void testPostfixAstDepthLimits(TestSuite& suite) {
    constexpr const char* suffixes[] = {".x", "[1]", "()"};
    for (const char* suffix : suffixes) {
        const std::string accepted = appendRepeated("return value", suffix, 198);
        Parser boundary(accepted);
        assertRootDepth(suite, boundary, 200);

        const std::string rejected = appendRepeated("return value", suffix, 400);
        Parser longChain(rejected);
        assertDepthRejected(suite, longChain, "long member, index and call postfix chains fail safely");
    }
}

void testMixedAstDepthAccumulation(TestSuite& suite) {
    // Literal + table + return + function + local + do contribute six levels.
    const std::string accepted = appendRepeated("do local f = function() return {1", "+1", 194) + "} end end";
    Parser boundary(accepted);
    assertRootDepth(suite, boundary, 200);

    const std::string rejected = appendRepeated("do local f = function() return {1", "+1", 195) + "} end end";
    Parser beyondBoundary(rejected);
    assertDepthRejected(suite, beyondBoundary, "function bodies, table fields and statements share one depth limit");
}

void testStatementRecoveryPreservesDepthFailure(TestSuite& suite) {
    constexpr int additionCounts[] = {199, 600};
    for (const int count : additionCounts) {
        const std::string source = appendRepeated("local x = 1", "+1", count) +
                                   "; local valid = 1; return valid";
        Parser parser(source, ParserOptions{ParseRecoveryMode::StatementBoundary});
        assertDepthRejected(suite, parser, "statement recovery must not discard an AST depth failure");
    }
}

/**
 * @brief 生成深度嵌套的括号表达式
 * @param depth 嵌套深度
 * @return 生成的代码字符串
 */
std::string generateNestedParentheses(int depth) {
    std::ostringstream oss;
    oss << "local x = ";

    // 生成左括号
    for (int i = 0; i < depth; ++i) {
        oss << "(";
    }

    oss << "42";

    // 生成右括号
    for (int i = 0; i < depth; ++i) {
        oss << ")";
    }

    return oss.str();
}

/**
 * @brief 生成深度嵌套的if语句
 * @param depth 嵌套深度
 * @return 生成的代码字符串
 */
std::string generateNestedIfStatements(int depth) {
    std::ostringstream oss;

    // 生成嵌套的if语句
    for (int i = 0; i < depth; ++i) {
        oss << "if true then\n";
    }

    oss << "local x = 1\n";

    // 生成对应的end
    for (int i = 0; i < depth; ++i) {
        oss << "end\n";
    }

    return oss.str();
}

/**
 * @brief 生成深度嵌套的表构造器
 * @param depth 嵌套深度
 * @return 生成的代码字符串
 */
std::string generateNestedTables(int depth) {
    std::ostringstream oss;
    oss << "local x = ";

    // 生成嵌套的表
    for (int i = 0; i < depth; ++i) {
        oss << "{";
    }

    oss << "42";

    // 生成对应的右括号
    for (int i = 0; i < depth; ++i) {
        oss << "}";
    }

    return oss.str();
}

/**
 * @brief 测试正常深度的嵌套（应该成功）
 */
void testNormalDepthNesting(TestSuite& suite) {
    // 测试50层嵌套（低于递归限制）
    std::string code = generateNestedParentheses(50);

    Parser parser(code);
    auto parsed = parser.parse();
    ASSERT_TRUE(suite, parsed.has_value(), "Normal depth (50) parsing should produce an AST");
    if (parsed) {
        ASSERT_EQ(suite, static_cast<usize>(1), parsed->statements.size(),
                  "Normal depth (50) parsing should preserve the top-level statement");
    }
}

/**
 * @brief 测试接近限制的嵌套（应该成功）
 */
void testNearLimitDepthNesting(TestSuite& suite) {
    // 测试90层嵌套（接近表达式递归限制）
    std::string code = generateNestedParentheses(90);

    Parser parser(code);
    auto parsed = parser.parse();
    ASSERT_TRUE(suite, parsed.has_value(), "Near limit depth (90) parsing should produce an AST");
    if (parsed) {
        ASSERT_EQ(suite, static_cast<usize>(1), parsed->statements.size(),
                  "Near limit depth (90) parsing should preserve the top-level statement");
    }
}

/**
 * @brief 测试超过限制的嵌套（应该抛出异常）
 */
void testExceedLimitDepthNesting(TestSuite& suite) {
    // 测试150层嵌套（超过100的限制）
    std::string code = generateNestedParentheses(150);

    try {
        Parser parser(code);
        auto parsed = parser.parse();
        if (!parsed) {
            throw parsed.error();
        }
        Chunk chunk = std::move(*parsed);
        ASSERT_TRUE(suite, false, "Exceed limit depth (150) should throw");
    } catch (const ParseError& e) {
        // 验证错误信息包含"too many syntax levels"
        std::string errorMsg = e.what();
        bool hasCorrectMessage = errorMsg.find("too many syntax levels") != std::string::npos;
        ASSERT_TRUE(suite, hasCorrectMessage, "Exceed limit depth (150) throws correct error");
    }
}

/**
 * @brief 测试深度嵌套的if语句
 */
void testNestedIfStatements(TestSuite& suite) {
    // 测试150层嵌套if语句（超过100的限制）
    std::string code = generateNestedIfStatements(150);

    try {
        Parser parser(code);
        auto parsed = parser.parse();
        if (!parsed) {
            throw parsed.error();
        }
        Chunk chunk = std::move(*parsed);
        ASSERT_TRUE(suite, false, "Deeply nested if statements should throw");
    } catch (const ParseError& e) {
        std::string errorMsg = e.what();
        bool hasCorrectMessage = errorMsg.find("too many syntax levels") != std::string::npos;
        ASSERT_TRUE(suite, hasCorrectMessage, "Nested if statements throw correct error");
    }
}

void testRightAssociativeExpressionLimit(TestSuite& suite) {
    std::string code = "local a; a=a";
    for (int i = 0; i < 400; ++i) {
        code += "..a";
    }

    try {
        Parser parser(code);
        auto parsed = parser.parse();
        if (!parsed) {
            throw parsed.error();
        }
        ASSERT_TRUE(suite, false, "Deep concat chain should throw syntax level error");
    } catch (const ParseError& e) {
        std::string errorMsg = e.what();
        bool hasCorrectMessage = errorMsg.find("too many syntax levels") != std::string::npos;
        ASSERT_TRUE(suite, hasCorrectMessage, "Deep concat chain throws correct error");
    }
}

void testNestedCallArgumentLimit(TestSuite& suite) {
    std::string code = "local a; ";
    for (int i = 0; i < 400; ++i) {
        code += "a(";
    }

    try {
        Parser parser(code);
        auto parsed = parser.parse();
        if (!parsed) {
            throw parsed.error();
        }
        ASSERT_TRUE(suite, false, "Deep call-argument chain should throw syntax level error");
    } catch (const ParseError& e) {
        std::string errorMsg = e.what();
        bool hasCorrectMessage = errorMsg.find("too many syntax levels") != std::string::npos;
        ASSERT_TRUE(suite, hasCorrectMessage, "Deep call-argument chain throws correct error");
    }
}

void testLua51FunctionVariableLimits(TestSuite& suite) {
    std::string upvalueSource = "function foo ()\n  local ";
    for (int j = 1; j <= 70; ++j) {
        upvalueSource += "a" + std::to_string(j) + ", ";
    }
    upvalueSource += "b\n";
    for (int j = 1; j <= 70; ++j) {
        upvalueSource += "function foo" + std::to_string(j) + " ()\n a" + std::to_string(j) + "=3\n";
    }

    try {
        Parser parser(upvalueSource);
        auto parsed = parser.parse();
        if (!parsed) {
            throw parsed.error();
        }
        ASSERT_TRUE(suite, false, "Too many upvalues should throw");
    } catch (const ParseError& e) {
        std::string errorMsg = e.what();
        ASSERT_TRUE(suite, errorMsg.find("line 3") != std::string::npos,
                    "Too many upvalues reports first nested function line");
    }

    std::string localSource = "\nfunction foo ()\n  local ";
    for (int j = 1; j <= 300; ++j) {
        localSource += "a" + std::to_string(j) + ", ";
    }
    localSource += "b\n";

    try {
        Parser parser(localSource);
        auto parsed = parser.parse();
        if (!parsed) {
            throw parsed.error();
        }
        ASSERT_TRUE(suite, false, "Too many locals should throw");
    } catch (const ParseError& e) {
        std::string errorMsg = e.what();
        ASSERT_TRUE(suite, errorMsg.find("line 2") != std::string::npos, "Too many locals reports function line");
    }
}

} // 命名空间

/**
 * @brief 注册递归深度测试
 */
void registerParserRecursionTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest(kSuiteName, "normal depth nesting", testNormalDepthNesting);
    registry.registerTest(kSuiteName, "near limit depth nesting", testNearLimitDepthNesting);
    registry.registerTest(kSuiteName, "exceed limit depth nesting", testExceedLimitDepthNesting);
    registry.registerTest(kSuiteName, "nested if statements", testNestedIfStatements);
    registry.registerTest(kSuiteName, "right associative expression limit", testRightAssociativeExpressionLimit);
    registry.registerTest(kSuiteName, "nested call argument limit", testNestedCallArgumentLimit);
    registry.registerTest(kSuiteName, "lua51 function variable limits", testLua51FunctionVariableLimits);
    registry.registerTest(kSuiteName, "left associative AST depth boundary", testLeftAssociativeAstDepthBoundary);
    registry.registerTest(kSuiteName, "configured AST depth limit", testConfiguredAstDepthLimit);
    registry.registerTest(kSuiteName, "postfix AST depth limits", testPostfixAstDepthLimits);
    registry.registerTest(kSuiteName, "mixed AST depth accumulation", testMixedAstDepthAccumulation);
    registry.registerTest(kSuiteName, "statement recovery preserves depth failure",
                          testStatementRecoveryPreservesDepthFailure);
}
