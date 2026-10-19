/**
 * @file test_lexer_number.cpp
 * @brief 验证词法分析器对非法数字的处理
 */

#include "../framework/test_framework.hpp"
#include "compiler/lexer/lexer.hpp"
#include <limits>
#include <string>
#include <variant>

using luax::usize;
using namespace luax::core;
using namespace LuaTest;

namespace {

const NumericLiteral& numericLiteral(const Token& token) {
    return std::get<NumericLiteral>(token.value);
}

} // 命名空间

// 合法数字应成功解析
static void testValidNumber(TestSuite& suite) {
    Lexer lexer("123.45e-1");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(t.type), "Valid number token type");
    ASSERT_TRUE(suite, std::holds_alternative<LuaNumber>(numericLiteral(t)), "Valid number has number value");
}

// 非法数字 123abc 应返回错误
static void testMalformedNumberTrailingId(TestSuite& suite) {
    Lexer lexer("123abc");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Error), static_cast<int>(t.type),
              "Malformed number returns error token");
    ASSERT_EQ(suite, std::string("123abc"), t.lexeme, "Error token carries offending lexeme");
}

// 非法十六进制 0x1G 应返回错误
static void testMalformedHexTrailingLetter(TestSuite& suite) {
    Lexer lexer("0x1G");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Error), static_cast<int>(t.type), "Malformed hex returns error token");
    ASSERT_EQ(suite, std::string("0x1G"), t.lexeme, "Malformed hex carries full offending lexeme");
    ASSERT_EQ(suite, std::string("Malformed hexadecimal number"), t.errorMessage, "Malformed hex carries diagnostic");
}

static void testLuauIntegerLiteralSyntaxIsRejected(TestSuite& suite) {
    Lexer suffix("123i");
    ASSERT_EQ(suite, static_cast<int>(TokenType::Error), static_cast<int>(suffix.nextToken().type),
              "Luau integer suffix is not Luax syntax");

    Lexer separator("1_000");
    ASSERT_EQ(suite, static_cast<int>(TokenType::Error), static_cast<int>(separator.nextToken().type),
              "Luau numeric separator is not Luax syntax");

    Lexer binary("0b1010");
    ASSERT_EQ(suite, static_cast<int>(TokenType::Error), static_cast<int>(binary.nextToken().type),
              "Luau binary literal is not Luax syntax");
}

// 有效十六进制整数应按 Lua 5.1 规则解析
static void testValidHexNumbers(TestSuite& suite) {
    Lexer lexer("0x1 0xA 0xAB");

    Token one = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(one.type), "0x1 token type");
    ASSERT_EQ(suite, LuaInteger{1}, std::get<LuaInteger>(numericLiteral(one)), "0x1 exact integer value");

    Token ten = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(ten.type), "0xA token type");
    ASSERT_EQ(suite, LuaInteger{10}, std::get<LuaInteger>(numericLiteral(ten)), "0xA exact integer value");

    Token ab = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(ab.type), "0xAB token type");
    ASSERT_EQ(suite, LuaInteger{171}, std::get<LuaInteger>(numericLiteral(ab)), "0xAB exact integer value");
}

static void testExactIntegerClassification(TestSuite& suite) {
    Lexer lexer("0 9007199254740993 9223372036854775807 9223372036854775808 9223372036854775809 "
                "0x7fffffffffffffff 0x8000000000000000 0xffffffffffffffff 0x10000000000000000 1.0 1e0");

    Token zero = lexer.nextToken();
    ASSERT_EQ(suite, LuaInteger{0}, std::get<LuaInteger>(numericLiteral(zero)), "zero is an exact integer");

    Token aboveDoubleExact = lexer.nextToken();
    ASSERT_EQ(suite, LuaInteger{9007199254740993LL}, std::get<LuaInteger>(numericLiteral(aboveDoubleExact)),
              "2^53+1 stays exact in the lexer");

    Token maximum = lexer.nextToken();
    ASSERT_EQ(suite, std::numeric_limits<LuaInteger>::max(), std::get<LuaInteger>(numericLiteral(maximum)),
              "INT64_MAX stays exact in the lexer");

    Token minimumMagnitude = lexer.nextToken();
    ASSERT_TRUE(suite, std::holds_alternative<IntegerMinMagnitudeLiteral>(numericLiteral(minimumMagnitude)),
                "2^63 keeps a dedicated magnitude until unary-minus folding");

    Token aboveSignedRange = lexer.nextToken();
    ASSERT_TRUE(suite, std::holds_alternative<LuaNumber>(numericLiteral(aboveSignedRange)),
                "positive integral syntax above 2^63 becomes number");

    Token hexMaximum = lexer.nextToken();
    ASSERT_EQ(suite, std::numeric_limits<LuaInteger>::max(), std::get<LuaInteger>(numericLiteral(hexMaximum)),
              "hex INT64_MAX stays exact");

    Token hexMinimumMagnitude = lexer.nextToken();
    ASSERT_TRUE(suite, std::holds_alternative<IntegerMinMagnitudeLiteral>(numericLiteral(hexMinimumMagnitude)),
                "hex 2^63 keeps the minimum-magnitude sentinel");

    Token hexUnsignedMaximum = lexer.nextToken();
    ASSERT_TRUE(suite, std::holds_alternative<LuaNumber>(numericLiteral(hexUnsignedMaximum)),
                "hex unsigned maximum outside int64 becomes number");

    Token hexAboveUnsignedRange = lexer.nextToken();
    ASSERT_TRUE(suite, std::holds_alternative<LuaNumber>(numericLiteral(hexAboveUnsignedRange)),
                "hex syntax above uint64 remains a valid number");

    Token decimalPoint = lexer.nextToken();
    ASSERT_TRUE(suite, std::holds_alternative<LuaNumber>(numericLiteral(decimalPoint)),
                "a decimal point forces number classification");

    Token exponent = lexer.nextToken();
    ASSERT_TRUE(suite, std::holds_alternative<LuaNumber>(numericLiteral(exponent)),
                "an exponent forces number classification");
}

// 长字符串应丢弃起始分隔符后的首行换行
static void testLongStringSkipFirstNewline(TestSuite& suite) {
    Lexer lexer("[[\nabc]]");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::String), static_cast<int>(t.type), "Long string token type");
    auto strPtr = std::get_if<OwnedStr>(&t.value);
    ASSERT_TRUE(suite, strPtr != nullptr, "Long string has string value");
    if (strPtr) {
        ASSERT_EQ(suite, std::string("abc"), *strPtr, "Leading newline is stripped");
    }
}

// 长注释起始换行应被忽略，后续第一个token行号应为2
static void testLongCommentSkipFirstNewline(TestSuite& suite) {
    Lexer lexer("--[[\ncomment]]123");
    Token t = lexer.nextToken();
    std::string msg = std::string("Number after long comment, got ") + tokenTypeToString(t.type);
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(t.type), msg);
    ASSERT_EQ(suite, 2, t.line, "Line number accounts for stripped first newline");
}

// 长注释中不匹配的 ]=*] 分隔符不应吞掉可能构成真正结束符的后续字符
static void testLongCommentMismatchedCloseRestoresInput(TestSuite& suite) {
    Lexer lexer("--[===[\n]=]===]\nlocal value = 1");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Local), static_cast<int>(t.type), "Token after tricky long comment");
    ASSERT_EQ(suite, 3, t.line, "Line after tricky long comment");
}

// 独立解释器兼容 Lua 5.1：首行 #! 应作为注释跳过
static void testInitialShebangLineIsSkipped(TestSuite& suite) {
    Lexer lexer("#!/usr/bin/env lua\nreturn 1");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Return), static_cast<int>(t.type), "Shebang skips to return token");
    ASSERT_EQ(suite, 2, t.line, "Return line after shebang");
}

// Lua 5.1 接受没有小数部分的尾随小数点，但 1..2 仍应保留为数字加连接符
static void testTrailingDotNumbersDoNotConsumeConcat(TestSuite& suite) {
    Lexer trailing("1. 1.e2 .1");

    Token one = trailing.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(one.type), "1. token type");
    ASSERT_EQ(suite, 1.0, std::get<LuaNumber>(numericLiteral(one)), "1. number value");

    Token hundred = trailing.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(hundred.type), "1.e2 token type");
    ASSERT_EQ(suite, 100.0, std::get<LuaNumber>(numericLiteral(hundred)), "1.e2 number value");

    Token fraction = trailing.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(fraction.type), ".1 token type");
    ASSERT_EQ(suite, 0.1, std::get<LuaNumber>(numericLiteral(fraction)), ".1 number value");

    Lexer concat("1..2");
    Token left = concat.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Number), static_cast<int>(left.type), "1..2 left number");
    ASSERT_EQ(suite, LuaInteger{1}, std::get<LuaInteger>(numericLiteral(left)), "1..2 left integer value");

    Token dots = concat.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Concat), static_cast<int>(dots.type), "1..2 concat token");
}

// 单行注释应在 LF、CR、CRLF 或 LFCR 处结束
static void testLineCommentStopsAtCarriageReturn(TestSuite& suite) {
    Lexer lexer("--comment\rb");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Name), static_cast<int>(t.type), "Name after CR line comment");
    ASSERT_EQ(suite, std::string("b"), t.lexeme, "Name after CR line comment lexeme");
    ASSERT_EQ(suite, 2, t.line, "Name line after CR line comment");
    ASSERT_EQ(suite, 1, t.column, "Name column after CR line comment");
}

// 失败的长字符串探测不能吞掉 [ 后面的 =
static void testFailedLongStringProbeRestoresInput(TestSuite& suite) {
    Lexer lexer("[==x");

    Token left = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(static_cast<TokenType>('[')), static_cast<int>(left.type), "First token is '['");

    Token eq = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Eq), static_cast<int>(eq.type),
              "'==' is preserved after failed probe");
    ASSERT_EQ(suite, std::string("=="), eq.lexeme, "'==' lexeme after failed probe");

    Token name = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Name), static_cast<int>(name.type),
              "Name after failed probe is preserved");
    ASSERT_EQ(suite, std::string("x"), name.lexeme, "Name lexeme after failed probe");
}

// 长字符串中的不匹配结束符应作为内容保留
static void testLongStringMismatchedClosePreservesContent(TestSuite& suite) {
    Lexer lexer("[=[a]==]b]=]");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::String), static_cast<int>(t.type), "Long string token type");
    auto strPtr = std::get_if<OwnedStr>(&t.value);
    ASSERT_TRUE(suite, strPtr != nullptr, "Long string has string value");
    if (strPtr) {
        ASSERT_EQ(suite, std::string("a]==]b"), *strPtr, "Mismatched close delimiter is content");
    }
}

// 长字符串正文中的 CRLF/LFCR 应按 Lua 5.1 规范归一为 '\n'
static void testLongStringNormalizesNewlines(TestSuite& suite) {
    Lexer lexer("[[a\r\nb\n\rc]]");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::String), static_cast<int>(t.type), "Long string token type");
    auto strPtr = std::get_if<OwnedStr>(&t.value);
    ASSERT_TRUE(suite, strPtr != nullptr, "Long string has string value");
    if (strPtr) {
        ASSERT_EQ(suite, std::string("a\nb\nc"), *strPtr, "Long string newlines are normalized");
    }
}

// 未闭合长注释应返回词法错误，而不是静默 EOF
static void testUnterminatedLongComment(TestSuite& suite) {
    Lexer lexer("--[[abc");
    Token t = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Error), static_cast<int>(t.type),
              "Unterminated long comment returns error");
    ASSERT_EQ(suite, std::string("Unterminated long comment"), t.errorMessage, "Long comment diagnostic");
    ASSERT_EQ(suite, 1, t.line, "Long comment error start line");
    ASSERT_EQ(suite, 1, t.column, "Long comment error start column");
}

// Lua 5.1 将 CRLF 和 LFCR 都视为单个换行
static void testCrLfAndLfCrLineColumns(TestSuite& suite) {
    Lexer lexer("a\r\nb\n\rc");

    Token a = lexer.nextToken();
    ASSERT_EQ(suite, 1, a.line, "a line");
    ASSERT_EQ(suite, 1, a.column, "a column");

    Token b = lexer.nextToken();
    ASSERT_EQ(suite, 2, b.line, "b line after CRLF");
    ASSERT_EQ(suite, 1, b.column, "b column after CRLF");

    Token c = lexer.nextToken();
    ASSERT_EQ(suite, 3, c.line, "c line after LFCR");
    ASSERT_EQ(suite, 1, c.column, "c column after LFCR");
}

// 普通 token 的列号不应再依赖 lexeme 长度反推
static void testTokenColumnAfterNewlineAndSpaces(TestSuite& suite) {
    Lexer lexer("a\n  b");
    (void)lexer.nextToken();

    Token b = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Name), static_cast<int>(b.type), "b token type");
    ASSERT_EQ(suite, 2, b.line, "b line");
    ASSERT_EQ(suite, 3, b.column, "b column");
}

// 短字符串中的反斜杠换行支持 CRLF，原始换行仍报错
static void testShortStringEscapedCrLfAndRawCr(TestSuite& suite) {
    Lexer escaped("'a\\\r\nb'");
    Token ok = escaped.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::String), static_cast<int>(ok.type), "Escaped CRLF string token type");
    auto strPtr = std::get_if<OwnedStr>(&ok.value);
    ASSERT_TRUE(suite, strPtr != nullptr, "Escaped CRLF string has value");
    if (strPtr) {
        ASSERT_EQ(suite, std::string("a\nb"), *strPtr, "Escaped CRLF is normalized");
    }

    Lexer raw("'a\rb'");
    Token error = raw.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Error), static_cast<int>(error.type),
              "Raw CR in short string is error");
    ASSERT_EQ(suite, std::string("Unterminated string"), error.errorMessage, "Raw CR diagnostic");
}

// 输入中真实的 NUL 字节不应被游标包装误判为 EOF
static void testEmbeddedNullByteIsNotEof(TestSuite& suite) {
    OwnedStr source("a\0b", 3);
    Lexer lexer(source);

    Token a = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Name), static_cast<int>(a.type), "Name before NUL");
    ASSERT_EQ(suite, std::string("a"), a.lexeme, "Name before NUL lexeme");

    Token nul = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Error), static_cast<int>(nul.type),
              "NUL byte is an unexpected character");
    ASSERT_EQ(suite, static_cast<usize>(1), nul.lexeme.size(), "NUL lexeme has one byte");
    ASSERT_TRUE(suite, nul.lexeme[0] == '\0', "NUL lexeme preserves byte");

    Token b = lexer.nextToken();
    ASSERT_EQ(suite, static_cast<int>(TokenType::Name), static_cast<int>(b.type), "Name after NUL");
    ASSERT_EQ(suite, std::string("b"), b.lexeme, "Name after NUL lexeme");
}

void registerLexerNumberTests() {
    auto& registry = TestRegistry::getInstance();
    registry.registerTest("Lexer Number", "Valid number", testValidNumber);
    registry.registerTest("Lexer Number", "Malformed number trailing id", testMalformedNumberTrailingId);
    registry.registerTest("Lexer Number", "Malformed hex trailing letter", testMalformedHexTrailingLetter);
    registry.registerTest("Lexer Number", "Luau integer literal syntax is rejected",
                          testLuauIntegerLiteralSyntaxIsRejected);
    registry.registerTest("Lexer Number", "Valid hex numbers", testValidHexNumbers);
    registry.registerTest("Lexer Number", "Exact integer classification", testExactIntegerClassification);
    registry.registerTest("Lexer Number", "Long string skip first newline", testLongStringSkipFirstNewline);
    registry.registerTest("Lexer Number", "Long comment skip first newline", testLongCommentSkipFirstNewline);
    registry.registerTest("Lexer Number", "Long comment mismatched close restores input",
                          testLongCommentMismatchedCloseRestoresInput);
    registry.registerTest("Lexer Number", "Initial shebang line is skipped", testInitialShebangLineIsSkipped);
    registry.registerTest("Lexer Number", "Trailing dot numbers do not consume concat",
                          testTrailingDotNumbersDoNotConsumeConcat);
    registry.registerTest("Lexer Number", "Line comment stops at CR", testLineCommentStopsAtCarriageReturn);
    registry.registerTest("Lexer Number", "Failed long string probe restores input",
                          testFailedLongStringProbeRestoresInput);
    registry.registerTest("Lexer Number", "Long string mismatched close preserves content",
                          testLongStringMismatchedClosePreservesContent);
    registry.registerTest("Lexer Number", "Long string normalizes newlines", testLongStringNormalizesNewlines);
    registry.registerTest("Lexer Number", "Unterminated long comment", testUnterminatedLongComment);
    registry.registerTest("Lexer Number", "CRLF and LFCR line columns", testCrLfAndLfCrLineColumns);
    registry.registerTest("Lexer Number", "Token column after newline and spaces",
                          testTokenColumnAfterNewlineAndSpaces);
    registry.registerTest("Lexer Number", "Short string CRLF handling", testShortStringEscapedCrLfAndRawCr);
    registry.registerTest("Lexer Number", "Embedded NUL byte is not EOF", testEmbeddedNullByteIsNotEof);
}
