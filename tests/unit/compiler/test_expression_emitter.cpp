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
#include <string>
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

Chunk makeMutatedUnaryChunk(RuntimeServices& services, usize unaryCount) {
    ReturnStmt returned;
    returned.values.push_back(makeLuaOwned<Expr>(&services.compilerAllocator, BoolExpr{}));
    Expr* cursor = returned.values.front().get();
    Chunk chunk;
    chunk.statements.push_back(makeLuaOwned<Stmt>(&services.compilerAllocator, std::move(returned)));
    for (usize index = 0; index < unaryCount; ++index) {
        UnaryExpr unary{};
        unary.op = UnaryExpr::Op::Not;
        unary.operand = makeLuaOwned<Expr>(&services.compilerAllocator, BoolExpr{});
        Expr* next = unary.operand.get();
        cursor->variant = std::move(unary);
        cursor = next;
    }
    return chunk;
}

Chunk makeMutatedStatementChunk(RuntimeServices& services, usize blockCount) {
    Chunk chunk;
    chunk.statements.push_back(makeLuaOwned<Stmt>(&services.compilerAllocator, EmptyStmt{}));
    Stmt* cursor = chunk.statements.front().get();
    for (usize index = 0; index < blockCount; ++index) {
        DoStmt block;
        block.body.push_back(makeLuaOwned<Stmt>(&services.compilerAllocator, EmptyStmt{}));
        Stmt* next = block.body.front().get();
        cursor->variant = std::move(block);
        cursor = next;
    }
    return chunk;
}

void assertAstDepthRejected(TestSuite& suite, CodeGenerator& codegen, const Chunk& chunk) {
    auto generated = codegen.tryGenerate(chunk, "=(mutated-ast-depth)");
    ASSERT_FALSE(suite, generated.has_value(), "codegen independently rejects excessive actual AST depth");
    if (!generated) {
        ASSERT_TRUE(suite, std::string(generated.error().what()).find("AST depth limit") != std::string::npos,
                    "codegen returns an explicit AST depth diagnostic");
    }
}

void assertShallowGeneration(TestSuite& suite, CodeGenerator& codegen, RuntimeServices& services) {
    const Chunk shallow = makeMutatedUnaryChunk(services, 4);
    auto generated = codegen.tryGenerate(shallow, "=(codegen-depth-recovery)");
    ASSERT_TRUE(suite, generated.has_value() && *generated != nullptr,
                "same code generator accepts a shallow tree after a depth rejection");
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

void testCodegenRejectsMutatedExpressionDepth(TestSuite& suite) {
    EngineContext context(testMemoryResource());
    context.compilationPolicy().maxNesting = 1'000;
    RuntimeServices services = context.services();
    CodeGenerator codegen(services);
    const Chunk deep = makeMutatedUnaryChunk(services, 199);
    ASSERT_EQ(suite, static_cast<usize>(2), deep.statements.front()->getDepth(),
              "post-construction expression mutation leaves the return depth cache shallow");
    const auto& returned = std::get<ReturnStmt>(deep.statements.front()->variant);
    ASSERT_EQ(suite, static_cast<usize>(1), returned.values.front()->getDepth(),
              "post-construction unary mutation leaves the expression depth cache shallow");
    assertAstDepthRejected(suite, codegen, deep);
    assertShallowGeneration(suite, codegen, services);
}

void testCodegenRejectsMutatedStatementDepth(TestSuite& suite) {
    EngineContext context(testMemoryResource());
    RuntimeServices services = context.services();
    CodeGenerator codegen(services);
    const Chunk deep = makeMutatedStatementChunk(services, 200);
    ASSERT_EQ(suite, static_cast<usize>(1), deep.statements.front()->getDepth(),
              "post-construction statement mutation leaves the depth cache shallow");
    assertAstDepthRejected(suite, codegen, deep);
    assertShallowGeneration(suite, codegen, services);
}

void testCodegenRespectsConfiguredAstDepth(TestSuite& suite) {
    EngineContext context(testMemoryResource());
    context.compilationPolicy().maxNesting = 16;
    RuntimeServices services = context.services();
    CodeGenerator codegen(services);
    const Chunk boundary = makeMutatedUnaryChunk(services, 14);
    auto generated = codegen.tryGenerate(boundary, "=(configured-ast-depth-boundary)");
    ASSERT_TRUE(suite, generated.has_value() && *generated != nullptr,
                "14 unary operators plus a literal and return fit the configured 16-level limit");
    const Chunk deep = makeMutatedUnaryChunk(services, 15);
    assertAstDepthRejected(suite, codegen, deep);
    assertShallowGeneration(suite, codegen, services);
}

void registerExpressionEmitterTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest(kSuiteName, "Public Boundary", testExpressionEmitterPublicBoundary);
    registry.registerTest(kSuiteName, "Lowers Immediate Values", testExpressionEmitterLowersImmediateValues);
    registry.registerTest(kSuiteName, "Materializes Number Payload", testExpressionEmitterMaterializesNumberPayload);
    registry.registerTest(kSuiteName, "Materializes Integer Payload", testExpressionEmitterMaterializesIntegerPayload);
    registry.registerTest(kSuiteName, "Does Not Mutate Committed Proto", testExpressionEmitterDoesNotMutateCommittedProto);
    registry.registerTest(kSuiteName, "Rejects Mutated Expression Depth", testCodegenRejectsMutatedExpressionDepth);
    registry.registerTest(kSuiteName, "Rejects Mutated Statement Depth", testCodegenRejectsMutatedStatementDepth);
    registry.registerTest(kSuiteName, "Respects Configured AST Depth", testCodegenRespectsConfiguredAstDepth);
}
