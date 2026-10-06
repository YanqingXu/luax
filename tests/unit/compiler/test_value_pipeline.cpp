/**
 * @file test_value_pipeline.cpp
 * @brief PR-4 ValueResult Pipeline unit tests
 *
 * Tests the emitValue / dischargeValue / valueToRK / valueToAnyReg / forceSingleValue pipeline.
 * Covers literals, name reads, paren expressions, RK encoding, and runtime correctness.
 */

#include "../framework/test_framework.hpp"
#include "../framework/runtime_fixture.hpp"
#include "compiler/lexer/lexer.hpp"
#include "compiler/parser/parser.hpp"
#include "compiler/codegen/codegen.hpp"
#include "compiler/codegen/codegen_types.hpp"
#include "bytecode/opcode.hpp"
#include "core/string_pool.hpp"
#include "core/function.hpp"
#include "stdlib/base_library.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm.hpp"

#include <limits>

using namespace Lua;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "ValueResult Pipeline";

LuaState* createFullState() {
    RuntimeServices services = compilerTestServices();
    auto state = LuaState::create(services);
    installBaseLibrary(*state, *state->getGlobalTable());
    return state.release();
}

bool runLua(LuaState* L, const char* code) {
    try {
        RuntimeServices services(L->getGlobalState());
        Parser parser(code, services);
        auto parsed = parser.parse();
        if (!parsed) {
            throw parsed.error();
        }
        Chunk chunk = std::move(*parsed);
        CodeGenerator codegen(services);
        Proto* proto = codegen.generate(chunk, "test_value_pipeline");
        if (proto == nullptr)
            return false;

        Function* func = services.gc.create<Function>(proto);
        func->setEnv(L->getGlobalTable());
        VM::execute(services, L, func);
        return true;
    } catch (...) {
        return false;
    }
}

Proto* generateProto(const char* code) {
    RuntimeServices services = compilerTestServices();
    Parser parser(code, services);
    auto parsed = parser.parse();
    if (!parsed) {
        throw parsed.error();
    }
    Chunk chunk = std::move(*parsed);
    CodeGenerator codegen(services);
    return codegen.generate(chunk);
}

int countOpcode(const char* code, OpCode op) {
    Proto* proto = generateProto(code);
    int count = 0;
    for (size_t i = 0; i < proto->getInstructionCount(); i++) {
        if (GET_OPCODE(proto->getInstruction(i)) == op)
            count++;
    }
    return count;
}

bool hasOpcode(const char* code, OpCode op) {
    return countOpcode(code, op) > 0;
}

} // namespace

// =====================================================================
// Bytecode-level tests for literal ValueResult
// =====================================================================

void testValueNilBytecode(TestSuite& suite) {
    // local x = nil -> LOADNIL
    ASSERT_TRUE(suite, hasOpcode("local x = nil", OpCode::LOADNIL), "nil literal generates LOADNIL");
}

void testValueBoolBytecode(TestSuite& suite) {
    // local x = true -> LOADBOOL
    ASSERT_TRUE(suite, hasOpcode("local x = true", OpCode::LOADBOOL), "true literal generates LOADBOOL");
    ASSERT_TRUE(suite, hasOpcode("local x = false", OpCode::LOADBOOL), "false literal generates LOADBOOL");
}

void testValueNumberBytecode(TestSuite& suite) {
    // local x = 42 -> LOADK
    ASSERT_TRUE(suite, hasOpcode("local x = 42", OpCode::LOADK), "number literal generates LOADK");
}

void testExactIntegerLiteralPipeline(TestSuite& suite) {
    constexpr LuaInteger aboveDoubleExact = 9007199254740993LL;
    constexpr LuaInteger negativeAboveDoubleExact = -9007199254740993LL;
    const char* source = "return 9007199254740993, 9223372036854775807, -9223372036854775808, -9007199254740993, "
                         "9223372036854775808, 1.0, 1e0, 0x20000000000001, -0x8000000000000000";

    Parser parser(source, ParserOptions{ParseRecoveryMode::FailFast, LanguageProfile::YanGameStrictV1});
    auto parsed = parser.parse();
    ASSERT_TRUE(suite, parsed.has_value(), "exact-integer source parses");
    if (!parsed || parsed->statements.empty()) {
        return;
    }

    const auto* returned = std::get_if<ReturnStmt>(&parsed->statements.front()->variant);
    ASSERT_TRUE(suite, returned != nullptr && returned->values.size() == 9,
                "all exact-integer boundary expressions reach the AST");
    if (returned == nullptr || returned->values.size() != 9) {
        return;
    }

    const auto* exactAst = std::get_if<NumberExpr>(&returned->values[0]->variant);
    ASSERT_TRUE(suite, exactAst != nullptr && std::holds_alternative<LuaInteger>(exactAst->value),
                "2^53+1 is an integer AST payload");
    if (exactAst != nullptr && std::holds_alternative<LuaInteger>(exactAst->value)) {
        ASSERT_EQ(suite, aboveDoubleExact, std::get<LuaInteger>(exactAst->value), "integer AST payload remains exact");
    }

    const auto* minUnary = std::get_if<UnaryExpr>(&returned->values[2]->variant);
    const auto* minMagnitude = minUnary != nullptr ? std::get_if<NumberExpr>(&minUnary->operand->variant) : nullptr;
    ASSERT_TRUE(suite,
                minMagnitude != nullptr && std::holds_alternative<IntegerMinMagnitudeLiteral>(minMagnitude->value),
                "INT64_MIN keeps its exact 2^63 magnitude in the AST until unary-minus lowering");

    const auto* exactHexAst = std::get_if<NumberExpr>(&returned->values[7]->variant);
    ASSERT_TRUE(suite,
                exactHexAst != nullptr && std::holds_alternative<LuaInteger>(exactHexAst->value) &&
                    std::get<LuaInteger>(exactHexAst->value) == aboveDoubleExact,
                "hex 2^53+1 is an exact integer AST payload");
    const auto* minHexUnary = std::get_if<UnaryExpr>(&returned->values[8]->variant);
    const auto* minHexMagnitude =
        minHexUnary != nullptr ? std::get_if<NumberExpr>(&minHexUnary->operand->variant) : nullptr;
    ASSERT_TRUE(
        suite, minHexMagnitude != nullptr && std::holds_alternative<IntegerMinMagnitudeLiteral>(minHexMagnitude->value),
        "hex INT64_MIN retains the exact 2^63 magnitude until unary-minus lowering");

    RuntimeServices services = compilerTestServices();
    CodeGenerator codegen(services);
    Proto* proto = codegen.generate(*parsed, "exact_integer_literal_pipeline");

    bool hasAboveDoubleExact = false;
    bool hasMaximum = false;
    bool hasMinimum = false;
    bool hasNegativeAboveDoubleExact = false;
    bool hasPositiveOutOfRangeNumber = false;
    bool hasExplicitNumber = false;
    for (usize i = 0; i < proto->getConstantCount(); ++i) {
        const Value& constant = proto->getConstant(i);
        if (constant.isInteger()) {
            hasAboveDoubleExact |= constant.asInteger() == aboveDoubleExact;
            hasMaximum |= constant.asInteger() == std::numeric_limits<LuaInteger>::max();
            hasMinimum |= constant.asInteger() == std::numeric_limits<LuaInteger>::min();
            hasNegativeAboveDoubleExact |= constant.asInteger() == negativeAboveDoubleExact;
        } else if (constant.isNumber()) {
            hasPositiveOutOfRangeNumber |= constant.asNumber() == 9223372036854775808.0;
            hasExplicitNumber |= constant.asNumber() == 1.0;
        }
    }

    ASSERT_TRUE(suite, hasAboveDoubleExact, "2^53+1 reaches Proto as an exact integer constant");
    ASSERT_TRUE(suite, hasMaximum, "INT64_MAX reaches Proto as an exact integer constant");
    ASSERT_TRUE(suite, hasMinimum, "INT64_MIN reaches Proto as an exact integer constant");
    ASSERT_TRUE(suite, hasNegativeAboveDoubleExact, "negative 2^53+1 reaches Proto exactly");
    ASSERT_TRUE(suite, hasPositiveOutOfRangeNumber, "positive 2^63 remains a number constant");
    ASSERT_TRUE(suite, hasExplicitNumber, "decimal/exponent syntax remains a number constant");
}

void testValueStringBytecode(TestSuite& suite) {
    // local x = "hello" -> LOADK
    ASSERT_TRUE(suite, hasOpcode("local x = \"hello\"", OpCode::LOADK), "string literal generates LOADK");
}

void testValueLocalReadBytecode(TestSuite& suite) {
    // local a = 1; local b = a -> might need MOVE or not depending on reg
    Proto* proto = generateProto("local a = 1\nlocal b = a");
    bool foundMove = false;
    for (size_t i = 0; i < proto->getInstructionCount(); i++) {
        if (GET_OPCODE(proto->getInstruction(i)) == OpCode::MOVE) {
            foundMove = true;
            break;
        }
    }
    // b = a where a is local may produce MOVE (if different registers)
    ASSERT_TRUE(suite, foundMove, "local read may generate MOVE");
}

void testValueGlobalReadBytecode(TestSuite& suite) {
    // local x = foo -> GETGLOBAL
    ASSERT_TRUE(suite, hasOpcode("local x = foo", OpCode::GETGLOBAL), "global read generates GETGLOBAL");
}

void testValueUpvalueReadBytecode(TestSuite& suite) {
    // upvalue read generates GETUPVAL in the inner proto
    const char* code = R"(
        local a = 1
        local f = function() return a end
    )";
    Proto* outerProto = generateProto(code);
    // Inner function should have GETUPVAL
    ASSERT_TRUE(suite, outerProto->getSubProtoCount() > 0, "inner function proto exists");
    Proto* innerProto = outerProto->getSubProto(0);
    bool found = false;
    for (size_t i = 0; i < innerProto->getInstructionCount(); i++) {
        if (GET_OPCODE(innerProto->getInstruction(i)) == OpCode::GETUPVAL)
            found = true;
    }
    ASSERT_TRUE(suite, found, "upvalue read generates GETUPVAL in inner proto");
}

// =====================================================================
// Bytecode-level tests for RK selection
// =====================================================================

void testValueRKConstantEncoding(TestSuite& suite) {
    // a + 1 -> ADD uses RK for the constant 1
    const char* code = "local a = 10\nlocal b = a + 1";
    Proto* proto = generateProto(code);
    bool foundAdd = false;
    for (size_t i = 0; i < proto->getInstructionCount(); i++) {
        Instruction inst = proto->getInstruction(i);
        if (GET_OPCODE(inst) == OpCode::ADD) {
            foundAdd = true;
            // Either B or C should be an RK constant (bit 8 set)
            i32 b = GETARG_B(inst);
            i32 c = GETARG_C(inst);
            ASSERT_TRUE(suite, ISK(b) || ISK(c), "ADD uses RK constant for literal operand");
            break;
        }
    }
    ASSERT_TRUE(suite, foundAdd, "a + 1 generates ADD instruction");
}

// =====================================================================
// ParenExpr tests (forceSingle semantics)
// =====================================================================

void testValueParenSingleBytecode(TestSuite& suite) {
    // (a) should be same as a
    const char* code = "local a = 10\nlocal b = (a)";
    ASSERT_TRUE(suite, hasOpcode(code, OpCode::MOVE), "parenthesized local generates MOVE");
}

void testValueParenCallSingle(TestSuite& suite) {
    // (f()) should collapse multret to single value
    const char* code = R"(
        local function f() return 1, 2, 3 end
        local x = (f())
    )";
    Proto* proto = generateProto(code);
    // The CALL in the outer proto should have C=2 (1 return value)
    bool foundCall = false;
    for (size_t i = 0; i < proto->getInstructionCount(); i++) {
        Instruction inst = proto->getInstruction(i);
        if (GET_OPCODE(inst) == OpCode::CALL) {
            foundCall = true;
            i32 c = GETARG_C(inst);
            ASSERT_EQ(suite, 2, c, "(f()) CALL has C=2 (1 return value)");
            break;
        }
    }
    ASSERT_TRUE(suite, foundCall, "(f()) generates CALL");
}

// =====================================================================
// FunctionExpr tests
// =====================================================================

void testValueFunctionExprBytecode(TestSuite& suite) {
    const char* code = "local f = function(x) return x end";
    ASSERT_TRUE(suite, hasOpcode(code, OpCode::CLOSURE), "function expression generates CLOSURE");
}

// =====================================================================
// Runtime correctness tests via emitValue
// =====================================================================

void testValueLiteralsRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local n = nil
        local t = true
        local f = false
        local num = 42
        local str = "hello"
        assert(n == nil)
        assert(t == true)
        assert(f == false)
        assert(num == 42)
        assert(str == "hello")
    )");
    ASSERT_TRUE(suite, ok, "all literal types produce correct runtime values");
    destroyTestState(L);
}

void testValueNameReadRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local a = 10
        local b = 20
        local c = a
        local d = b
        assert(c == 10)
        assert(d == 20)
    )");
    ASSERT_TRUE(suite, ok, "local name reads produce correct values");
    destroyTestState(L);
}

void testValueGlobalReadRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        g = 99
        local x = g
        assert(x == 99)
    )");
    ASSERT_TRUE(suite, ok, "global name read produces correct value");
    destroyTestState(L);
}

void testValueParenRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local a = 5
        local b = (a)
        local c = ((a))
        assert(b == 5)
        assert(c == 5)
    )");
    ASSERT_TRUE(suite, ok, "parenthesized expressions preserve value");
    destroyTestState(L);
}

void testValueParenCallRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local function f() return 1, 2, 3 end
        local x = (f())
        assert(x == 1, "paren call returns only first value")
        local a, b = (f())
        assert(a == 1)
        assert(b == nil, "(f()) should produce single value, b should be nil")
    )");
    ASSERT_TRUE(suite, ok, "(f()) collapses multret to single value at runtime");
    destroyTestState(L);
}

void testValueDoubleParenRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local a = 42
        local b = ((a))
        assert(b == 42, "double paren preserves value")
    )");
    ASSERT_TRUE(suite, ok, "double paren ((a)) works correctly");
    destroyTestState(L);
}

void testValueFunctionExprRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local f = function(x) return x + 1 end
        assert(f(10) == 11)
    )");
    ASSERT_TRUE(suite, ok, "function expression binds and executes correctly");
    destroyTestState(L);
}

void testValueArithRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local a = 10
        local b = a + 5
        local c = b * 2
        local d = c - 1
        local e = d / 3
        assert(b == 15)
        assert(c == 30)
        assert(d == 29)
    )");
    ASSERT_TRUE(suite, ok, "arithmetic chain produces correct values");
    destroyTestState(L);
}

void testValueStringConcatRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local s = "hello" .. " " .. "world"
        assert(s == "hello world")
    )");
    ASSERT_TRUE(suite, ok, "string concat produces correct result");
    destroyTestState(L);
}

void testValueFieldConcatRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        pkg_concat_probe = {path = "left", cpath = "right"}
        local s = pkg_concat_probe.path .. ";" .. pkg_concat_probe.cpath
        assert(s == "left;right")
    )");
    ASSERT_TRUE(suite, ok, "field concat keeps operands contiguous");
    destroyTestState(L);
}

void testValueTableIndexRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local t = {a = 10, b = 20}
        local x = t.a
        local y = t["b"]
        assert(x == 10)
        assert(y == 20)
    )");
    ASSERT_TRUE(suite, ok, "table index read produces correct values");
    destroyTestState(L);
}

void testValueCallResultRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local function pair() return 1, 2 end
        local a = pair()
        assert(a == 1, "call result single captures first value")
        local b, c = pair()
        assert(b == 1)
        assert(c == 2)
    )");
    ASSERT_TRUE(suite, ok, "call result correctly captured in locals");
    destroyTestState(L);
}

void testValueBlockLocalShadowEndsRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        function f() return "global" end
        do
            local f = function() return "local" end
            assert(f() == "local")
        end
        block_shadow_result = f()
    )");
    ASSERT_TRUE(suite, ok, "block local shadow does not leak after do-end");

    Value result = L->getGlobal("block_shadow_result");
    ASSERT_TRUE(suite, result.isString() && std::string(result.asString()->c_str()) == "global",
                "name after do-end resolves to global function");
    destroyTestState(L);
}

void testValueMixedLValueCallAssignmentRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        do
            local assert = assert
            do
                local inner = "closed before outer"
                assert(inner == "closed before outer")
            end
            local f = nil
            do
                local later = "also closed"
                assert(later == "also closed")
            end
        end

        a = {}
        function f() return 10, 11, 12 end
        a.x, b, a[1] = 1, 2, f()
        assert(a.x == 1 and b == 2 and a[1] == 10)
    )");
    ASSERT_TRUE(suite, ok, "mixed lvalue assignment evaluates trailing call");
    destroyTestState(L);
}

void testValueMultipleAssignmentFreezesReferencesRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        a = {10}
        function f(x) return x end
        a[1], f(a)[2], b, c = {alo = assert}, 10, a[1], tostring
        assert(a[1].alo == assert and a[2] == 10 and b == 10 and c == tostring)

        do
            local a = {10, 9; [f] = tostring}
            local b, c
            a[1], f(a)[2], b, c = {alo = assert}, 10, a[1], a[f], 6, f(a)
            assert(a[1].alo == assert and a[2] == 10 and b == 10 and c == tostring)
        end

        do
            local a, i, j, b
            a = {'a', 'b'}; i = 1; j = 2; b = a
            i, a[i], a, j, a[j], a[i+j] = j, i, i, b, j, i
            assert(i == 2 and b[1] == 1 and a == 1 and j == b and b[2] == 2 and b[3] == 1)
        end
    )");
    ASSERT_TRUE(suite, ok, "multiple assignment freezes lhs references before stores");
    destroyTestState(L);
}

void testNestedConditionsPreserveShortCircuitEffects(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local calls = ""
        local passed = 0
        local function probe(name, value)
            calls = calls .. name
            return value
        end

        if (probe("a", false) and probe("b", true)) or
           (not probe("c", false) and probe("d", true)) then
            passed = passed + 1
        end
        if not ((probe("e", true) or probe("f", false)) and
                (probe("g", false) or probe("h", true))) then
            error("unexpected negated condition")
        else
            passed = passed + 1
        end
        while not (probe("i", false) or not probe("j", true)) do
            passed = passed + 1
            break
        end
        repeat
            passed = passed + 1
        until probe("k", false) or not (probe("l", true) and probe("m", false))
        if (false and probe("n", true)) or (nil or ("truthy" and (1 < 2))) then
            passed = passed + 1
        end

        assert(passed == 5)
        assert(calls == "acdeghijklm", "conditions must evaluate only required operands in order")
    )");
    ASSERT_TRUE(suite, ok, "both jump polarities preserve nested and/or/not short-circuit effects");
    destroyTestState(L);
}

void testAssignmentCapturesTargetsBeforeRhsMutation(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local original = {}
        local t = original
        local i = 1
        local function replace()
            t = {}
            i = 2
            return 10, 20
        end
        t[i], i = replace()
        assert(original[1] == 10 and original[2] == nil)
        assert(t[1] == nil and t[2] == nil and i == 20)

        local order = ""
        local function receiver()
            order = order .. "t"
            return original
        end
        local function key()
            order = order .. "k"
            return 3
        end
        local function value(name, result)
            order = order .. name
            return result
        end
        receiver()[key()] = value("a", 30), value("b", 40)
        assert(original[3] == 30)
        assert(order == "tkab", "LHS capture precedes all RHS effects, including discarded values")
    )");
    ASSERT_TRUE(suite, ok, "assignment preserves table/key capture and RHS evaluation order");
    destroyTestState(L);
}

void testLocalDeclarationVisibilityAndRecursion(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local value = 7
        do
            local value = value + 1
            assert(value == 8, "initializer resolves the outer local")
        end
        assert(value == 7)
        local function factorial(n)
            if n == 0 then return 1 end
            return n * factorial(n - 1)
        end
        assert(factorial(5) == 120, "local function sees its own declaration")
    )");
    ASSERT_TRUE(suite, ok, "local initializers and recursive local functions keep their visibility rules");
    destroyTestState(L);
}

void testFunctionStatementBindsLocalRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        f = nil
        local f
        function f(x) return x + 1 end
        local_result = f(2)
        assert(type(_G.f) == "nil")
    )");
    ASSERT_TRUE(suite, ok, "function statement assigns existing local binding");

    Value result = L->getGlobal("local_result");
    ASSERT_TRUE(suite, result.isNumber() && result.asNumber() == 3, "local function statement result is callable");
    destroyTestState(L);
}

void testNestedNumericForUsesOuterControlRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"(
        local n = 5
        nested_for_sum = 0
        for i = 1, n do
            for j = i, 1, -1 do
                nested_for_sum = nested_for_sum + 1
            end
        end
        assert(nested_for_sum == n * (n + 1) / 2)
    )");
    ASSERT_TRUE(suite, ok, "nested numeric for copies outer control value into inner init");
    destroyTestState(L);
}

void testWhileBreakPatchesBeforeFollowingJumpBytecode(TestSuite& suite) {
    Proto* proto = generateProto(R"(
        function ID(x) return x end
        local a = (not nil and ((1 < 2) and (1 < 2)))
        local b = not ID(not nil and ID((1 < 2) and (1 < 2)))
        while ID(not nil and ID((1 < 2) and (1 < 2))) do WX2 = a; break end
        repeat
            if ((not nil and ((1 < 2) and (1 < 2)))) then break end
            assert(b)
        until not(ID(not nil and ID((1 < 2) and (1 < 2))))
    )");

    bool foundUnpatchedJump = false;
    for (size_t i = 0; i < proto->getInstructionCount(); i++) {
        Instruction inst = proto->getInstruction(i);
        if (GET_OPCODE(inst) == OpCode::JMP && GETARG_sBx(inst) == NO_JUMP) {
            foundUnpatchedJump = true;
            break;
        }
    }

    ASSERT_TRUE(suite, !foundUnpatchedJump, "while break is patched before the next jump-heavy statement");
}

// =====================================================================
// Registration
// =====================================================================

void registerValuePipelineTests() {
    auto& registry = TestRegistry::getInstance();

    // Bytecode tests
    registry.registerTest(kSuiteName, "Nil Bytecode", testValueNilBytecode);
    registry.registerTest(kSuiteName, "Bool Bytecode", testValueBoolBytecode);
    registry.registerTest(kSuiteName, "Number Bytecode", testValueNumberBytecode);
    registry.registerTest(kSuiteName, "Exact Integer Literal Pipeline", testExactIntegerLiteralPipeline);
    registry.registerTest(kSuiteName, "String Bytecode", testValueStringBytecode);
    registry.registerTest(kSuiteName, "Local Read Bytecode", testValueLocalReadBytecode);
    registry.registerTest(kSuiteName, "Global Read Bytecode", testValueGlobalReadBytecode);
    registry.registerTest(kSuiteName, "Upvalue Read Bytecode", testValueUpvalueReadBytecode);
    registry.registerTest(kSuiteName, "RK Constant Encoding", testValueRKConstantEncoding);
    registry.registerTest(kSuiteName, "Paren Single Bytecode", testValueParenSingleBytecode);
    registry.registerTest(kSuiteName, "Paren Call Single", testValueParenCallSingle);
    registry.registerTest(kSuiteName, "FunctionExpr Bytecode", testValueFunctionExprBytecode);

    // Runtime tests
    registry.registerTest(kSuiteName, "Literals Runtime", testValueLiteralsRuntime);
    registry.registerTest(kSuiteName, "Name Read Runtime", testValueNameReadRuntime);
    registry.registerTest(kSuiteName, "Global Read Runtime", testValueGlobalReadRuntime);
    registry.registerTest(kSuiteName, "Paren Runtime", testValueParenRuntime);
    registry.registerTest(kSuiteName, "Paren Call Runtime", testValueParenCallRuntime);
    registry.registerTest(kSuiteName, "Double Paren Runtime", testValueDoubleParenRuntime);
    registry.registerTest(kSuiteName, "FunctionExpr Runtime", testValueFunctionExprRuntime);
    registry.registerTest(kSuiteName, "Arithmetic Runtime", testValueArithRuntime);
    registry.registerTest(kSuiteName, "String Concat Runtime", testValueStringConcatRuntime);
    registry.registerTest(kSuiteName, "Field Concat Runtime", testValueFieldConcatRuntime);
    registry.registerTest(kSuiteName, "Table Index Runtime", testValueTableIndexRuntime);
    registry.registerTest(kSuiteName, "Call Result Runtime", testValueCallResultRuntime);
    registry.registerTest(kSuiteName, "Block Local Shadow Ends Runtime", testValueBlockLocalShadowEndsRuntime);
    registry.registerTest(kSuiteName, "Mixed LValue Call Assignment Runtime",
                          testValueMixedLValueCallAssignmentRuntime);
    registry.registerTest(kSuiteName, "Multiple Assignment Freezes References Runtime",
                          testValueMultipleAssignmentFreezesReferencesRuntime);
    registry.registerTest(kSuiteName, "Nested Conditions Preserve Short Circuit Effects",
                          testNestedConditionsPreserveShortCircuitEffects);
    registry.registerTest(kSuiteName, "Assignment Captures Targets Before RHS Mutation",
                          testAssignmentCapturesTargetsBeforeRhsMutation);
    registry.registerTest(kSuiteName, "Local Declaration Visibility And Recursion",
                          testLocalDeclarationVisibilityAndRecursion);
    registry.registerTest(kSuiteName, "Function Statement Binds Local Runtime", testFunctionStatementBindsLocalRuntime);
    registry.registerTest(kSuiteName, "Nested Numeric For Uses Outer Control Runtime",
                          testNestedNumericForUsesOuterControlRuntime);
    registry.registerTest(kSuiteName, "While Break Patches Before Following Jump Bytecode",
                          testWhileBreakPatchesBeforeFollowingJumpBytecode);
}
