/**
 * @file test_expression_emitter.cpp
 * @brief CodeGenerator 表达式转换边界测试。
 */

#include "../framework/test_framework.hpp"
#include "../framework/runtime_fixture.hpp"
#include "compiler/ast.hpp"
#include "compiler/codegen/codegen.hpp"
#include "compiler/codegen/codegen_types.hpp"
#include "compiler/codegen/expression_emitter.hpp"
#include "runtime/runtime_services.hpp"

#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

using luax::f64;
using luax::usize;
using namespace luax::core;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "Expression Emitter";

struct ImmediatePayload {
    ValueResult::ImmediateKind kind = ValueResult::ImmediateKind::None;
    bool boolValue = false;
    f64 numberValue = 0.0;
    LuaInteger integerValue = 0;
    bool matched = false;
};

ImmediatePayload readImmediatePayload(const ValueResult& value) {
    return value.visit(ValueResultVisitor{
        [](const ValueResult::Immediate& immediate) -> ImmediatePayload {
            return {immediate.kind, immediate.boolValue, immediate.numberValue, immediate.integerValue, true};
        },
        [](const auto&) -> ImmediatePayload { return {}; },
    });
}

Proto* compileReturnedLiteral(RuntimeServices& services, NumericLiteral literal) {
    NumberExpr number{};
    number.value = literal;
    ReturnStmt statement;
    statement.values.push_back(makeLuaOwned<Expr>(&services.compilerAllocator, std::move(number)));
    Chunk chunk;
    chunk.statements.push_back(makeLuaOwned<Stmt>(&services.compilerAllocator, std::move(statement)));
    CodeGenerator codegen(services);
    return codegen.generate(chunk, "test_expression_emitter");
}

} // 命名空间

void testExpressionEmitterPublicBoundary(TestSuite& suite) {
    using EmitValueResult = decltype(std::declval<ExpressionEmitter&>().emitValue(std::declval<const Expr&>()));
    using EmitCondResult = decltype(std::declval<ExpressionEmitter&>().emitCondResult(std::declval<const Expr&>()));
    using EmitLValueResult = decltype(std::declval<ExpressionEmitter&>().emitLValue(std::declval<const Expr&>()));
    constexpr bool constructibleFromFacade = std::is_constructible_v<ExpressionEmitter, CodeGenerator&>;
    constexpr bool emitValueKeepsContract = std::is_same_v<EmitValueResult, ValueResult>;
    constexpr bool emitCondKeepsContract = std::is_same_v<EmitCondResult, CondResult>;
    constexpr bool emitLValueKeepsContract = std::is_same_v<EmitLValueResult, LValueRef>;

    ASSERT_TRUE(suite, constructibleFromFacade, "ExpressionEmitter should be constructible from CodeGenerator facade");
    ASSERT_TRUE(suite, emitValueKeepsContract, "emitValue should keep the ValueResult contract");
    ASSERT_TRUE(suite, emitCondKeepsContract, "emitCondResult should keep the CondResult contract");
    ASSERT_TRUE(suite, emitLValueKeepsContract, "emitLValue should keep the LValueRef contract");
}

void testExpressionEmitterLowersImmediateValues(TestSuite& suite) {
    RuntimeServices services = compilerTestServices();
    CodeGenerator codegen(services);
    ExpressionEmitter expressions(codegen);

    NumberExpr number{};
    number.value = NumericLiteral{LuaNumber{42.5}};
    Expr numberExpr(number);

    ValueResult numberValue = expressions.emitValue(numberExpr);
    ImmediatePayload numberPayload = readImmediatePayload(numberValue);
    ASSERT_TRUE(suite, numberPayload.matched, "number literal should use the Immediate payload");
    ASSERT_EQ(suite, static_cast<int>(ValueResult::ImmediateKind::Number), static_cast<int>(numberPayload.kind),
              "number literal immediate kind should be number");
    ASSERT_EQ(suite, 42.5, numberPayload.numberValue, "number literal value should be preserved");

    NumberExpr integer{};
    integer.value = NumericLiteral{std::numeric_limits<LuaInteger>::max()};
    Expr integerExpr(integer);

    ValueResult integerValue = expressions.emitValue(integerExpr);
    ImmediatePayload integerPayload = readImmediatePayload(integerValue);
    ASSERT_TRUE(suite, integerPayload.matched, "integer literal should use the Immediate payload");
    ASSERT_EQ(suite, static_cast<int>(ValueResult::ImmediateKind::Integer), static_cast<int>(integerPayload.kind),
              "integer literal immediate kind should be integer");
    ASSERT_EQ(suite, std::numeric_limits<LuaInteger>::max(), integerPayload.integerValue,
              "integer literal value should remain exact");

    BoolExpr boolean{};
    boolean.value = true;
    Expr boolExpr(boolean);

    ValueResult boolValue = expressions.emitValue(boolExpr);
    ImmediatePayload boolPayload = readImmediatePayload(boolValue);
    ASSERT_TRUE(suite, boolPayload.matched, "boolean literal should use the Immediate payload");
    ASSERT_EQ(suite, static_cast<int>(ValueResult::ImmediateKind::Boolean), static_cast<int>(boolPayload.kind),
              "boolean literal immediate kind should be boolean");
    ASSERT_TRUE(suite, boolPayload.boolValue, "boolean literal value should be preserved");
}

void testExpressionEmitterMaterializesNumberPayload(TestSuite& suite) {
    RuntimeServices services = compilerTestServices();
    Proto* proto = compileReturnedLiteral(services, NumericLiteral{LuaNumber{21.0}});

    Instruction inst = proto->getInstruction(0);
    ASSERT_EQ(suite, static_cast<int>(OpCode::LOADK), static_cast<int>(GET_OPCODE(inst)),
              "materializeValue should dispatch from the variant payload");
    ASSERT_EQ(suite, 0, GETARG_A(inst), "materialized payload number targets the requested register");

    Value constant = proto->getConstant(static_cast<usize>(GETARG_Bx(inst)));
    ASSERT_TRUE(suite, constant.isNumber(), "payload number materializes as a numeric constant");
    ASSERT_EQ(suite, 21.0, constant.asNumber(), "payload number value is preserved");
}

void testExpressionEmitterMaterializesIntegerPayload(TestSuite& suite) {
    RuntimeServices services = compilerTestServices();
    constexpr LuaInteger expected = 9007199254740993LL;
    Proto* proto = compileReturnedLiteral(services, NumericLiteral{expected});

    const Instruction inst = proto->getInstruction(0);
    ASSERT_EQ(suite, static_cast<int>(OpCode::LOADK), static_cast<int>(GET_OPCODE(inst)),
              "integer materialization emits LOADK");
    const Value constant = proto->getConstant(static_cast<usize>(GETARG_Bx(inst)));
    ASSERT_TRUE(suite, constant.isInteger(), "integer payload materializes as an integer constant");
    ASSERT_EQ(suite, expected, constant.asInteger(), "materialized integer remains exact");
}

void testExpressionEmitterDoesNotMutateCommittedProto(TestSuite& suite) {
    RuntimeServices services = compilerTestServices();
    CodeGenerator codegen(services);
    Proto* proto = codegen.generate(Chunk{}, "test_expression_emitter_committed");
    const usize instructionCount = proto->getInstructionCount();
    const usize constantCount = proto->getConstantCount();
    ExpressionEmitter expressions(codegen);
    bool rejected = false;
    try {
        expressions.materializeValue(ValueResult::makeNumber(21.0), 0);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    ASSERT_TRUE(suite, rejected, "materialization requires an active generation transaction");
    ASSERT_EQ(suite, instructionCount, proto->getInstructionCount(), "committed bytecode remains unchanged");
    ASSERT_EQ(suite, constantCount, proto->getConstantCount(), "committed constants remain unchanged");
}

void registerExpressionEmitterTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest(kSuiteName, "Public Boundary", testExpressionEmitterPublicBoundary);
    registry.registerTest(kSuiteName, "Lowers Immediate Values", testExpressionEmitterLowersImmediateValues);
    registry.registerTest(kSuiteName, "Materializes Number Payload", testExpressionEmitterMaterializesNumberPayload);
    registry.registerTest(kSuiteName, "Materializes Integer Payload", testExpressionEmitterMaterializesIntegerPayload);
    registry.registerTest(kSuiteName, "Does Not Mutate Committed Proto", testExpressionEmitterDoesNotMutateCommittedProto);
}
