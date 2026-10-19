/**
 * @file test_codegen_result_types.cpp
 * @brief PR-1 结果类型兼容辅助函数的最小测试。
 */

#include "../framework/test_framework.hpp"
#include "compiler/codegen/codegen_types.hpp"

#include <type_traits>
#include <variant>

using luax::i32;
using luax::f64;
using namespace luax::core;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "Codegen Result Types";

struct ValuePayloadSnapshot {
    ValueResult::Kind payloadKind = ValueResult::Kind::None;
    ValueResult::ImmediateKind payloadImmediate = ValueResult::ImmediateKind::None;
    ValueResult::AccessKind payloadAccess = ValueResult::AccessKind::None;
    i32 payloadReg = -1;
    i32 payloadConstIndex = -1;
    i32 payloadAux = -1;
    i32 payloadInstructionPc = NO_JUMP;
    bool payloadBoolValue = false;
    f64 payloadNumberValue = 0.0;
    LuaInteger payloadIntegerValue = 0;
    bool payloadOwnsRegister = false;
    bool payloadIsMultiResult = false;
    bool payloadIsSingleValue = true;
};

ValuePayloadSnapshot snapshotValuePayload(const ValueResult& value) {
    return value.visit(ValueResultVisitor{
        [](const ValueResult::None&) -> ValuePayloadSnapshot { return {}; },
        [](const ValueResult::Immediate& immediate) -> ValuePayloadSnapshot {
            ValuePayloadSnapshot result;
            result.payloadKind = ValueResult::Kind::Immediate;
            result.payloadImmediate = immediate.kind;
            result.payloadBoolValue = immediate.boolValue;
            result.payloadNumberValue = immediate.numberValue;
            result.payloadIntegerValue = immediate.integerValue;
            return result;
        },
        [](const ValueResult::ConstantRef& constant) -> ValuePayloadSnapshot {
            ValuePayloadSnapshot result;
            result.payloadKind = ValueResult::Kind::Constant;
            result.payloadConstIndex = constant.constIndex;
            return result;
        },
        [](const ValueResult::RegisterRef& reg) -> ValuePayloadSnapshot {
            ValuePayloadSnapshot result;
            result.payloadKind = ValueResult::Kind::Register;
            result.payloadAccess = reg.access;
            result.payloadReg = reg.reg;
            result.payloadOwnsRegister = reg.ownsRegister;
            return result;
        },
        [](const ValueResult::PendingLoad& pending) -> ValuePayloadSnapshot {
            ValuePayloadSnapshot result;
            result.payloadKind = ValueResult::Kind::PendingLoad;
            result.payloadAccess = pending.access;
            result.payloadReg = pending.reg;
            result.payloadConstIndex = pending.constIndex;
            result.payloadAux = pending.aux;
            return result;
        },
        [](const ValueResult::Relocatable& relocatable) -> ValuePayloadSnapshot {
            ValuePayloadSnapshot result;
            result.payloadKind = ValueResult::Kind::Relocatable;
            result.payloadInstructionPc = relocatable.instructionPc;
            return result;
        },
        [](const ValueResult::MultiRet& multi) -> ValuePayloadSnapshot {
            ValuePayloadSnapshot result;
            result.payloadKind = ValueResult::Kind::MultiRet;
            result.payloadAccess = multi.access;
            result.payloadReg = multi.reg;
            result.payloadInstructionPc = multi.instructionPc;
            result.payloadIsMultiResult = true;
            result.payloadIsSingleValue = false;
            return result;
        },
        [](const ValueResult::PendingJump& pending) -> ValuePayloadSnapshot {
            ValuePayloadSnapshot result;
            result.payloadKind = ValueResult::Kind::PendingJump;
            result.payloadInstructionPc = pending.instructionPc;
            return result;
        },
    });
}

} // 命名空间

void testDefaultResultTypeState(TestSuite& suite) {
    PatchList patchList;
    CondResult cond;
    ValueResult value;
    LValueRef lvalue;
    CallResultInfo call;

    ASSERT_TRUE(suite, patchList.empty(), "PatchList defaults to empty");
    ASSERT_EQ(suite, 0, static_cast<int>(patchList.size()), "PatchList default size");
    ASSERT_EQ(suite, NO_JUMP, patchList.front(), "PatchList default front");

    ASSERT_TRUE(suite, cond.trueList.empty(), "CondResult default true list empty");
    ASSERT_TRUE(suite, cond.falseList.empty(), "CondResult default false list empty");
    ASSERT_FALSE(suite, cond.knownConstant, "CondResult default constant flag");

    ASSERT_EQ(suite, static_cast<int>(ValueResult::Kind::None),
              static_cast<int>(snapshotValuePayload(value).payloadKind), "ValueResult default payload kind");
    ASSERT_EQ(suite, static_cast<int>(LValueRef::Kind::None), static_cast<int>(lvalue.kind), "LValueRef default kind");
    ASSERT_EQ(suite, static_cast<int>(CallResultInfo::Kind::None), static_cast<int>(call.kind),
              "CallResultInfo default kind");
    ASSERT_FALSE(suite, lvalue.valid(), "LValueRef default invalid");
    ASSERT_FALSE(suite, call.valid(), "CallResultInfo default invalid");
}

void testPatchListAppendAndMerge(TestSuite& suite) {
    PatchList left;
    left.append(NO_JUMP);
    left.append(3);
    left.append(7);

    PatchList right;
    right.append(11);

    ASSERT_FALSE(suite, left.empty(), "PatchList append stores valid PCs");
    ASSERT_EQ(suite, 2, static_cast<int>(left.size()), "PatchList ignores NO_JUMP");
    ASSERT_EQ(suite, 3, left.front(), "PatchList front preserves first PC");

    PatchList merged = PatchList::merge(left, right);
    ASSERT_EQ(suite, 3, static_cast<int>(merged.size()), "PatchList merge combines entries");
    ASSERT_EQ(suite, 3, merged.front(), "PatchList merge keeps left front");

    left.append(right);
    ASSERT_EQ(suite, 3, static_cast<int>(left.size()), "PatchList append(list) concatenates entries");
}

void testValueResultVariantPrototype(TestSuite& suite) {
    using Variant = ValueResult::Variant;

    constexpr bool usesStdVariant =
        std::is_same_v<Variant,
                       std::variant<ValueResult::None, ValueResult::Immediate, ValueResult::ConstantRef,
                                    ValueResult::RegisterRef, ValueResult::PendingLoad, ValueResult::Relocatable,
                                    ValueResult::MultiRet, ValueResult::PendingJump>>;
    ASSERT_TRUE(suite, usesStdVariant, "ValueResult exposes a std::variant prototype payload");

    ValueResult none;
    ASSERT_TRUE(suite, snapshotValuePayload(none).payloadKind == ValueResult::Kind::None,
                "default ValueResult payload is None");

    ValueResult number = ValueResult::makeNumber(12.5);
    ValuePayloadSnapshot numberPayload = snapshotValuePayload(number);
    ASSERT_TRUE(suite, numberPayload.payloadKind == ValueResult::Kind::Immediate,
                "number ValueResult uses Immediate payload");
    ASSERT_EQ(suite, static_cast<int>(ValueResult::ImmediateKind::Number),
              static_cast<int>(numberPayload.payloadImmediate), "number payload keeps immediate kind");
    ASSERT_EQ(suite, 12.5, numberPayload.payloadNumberValue, "number payload keeps numeric value");

    constexpr LuaInteger expectedInteger = 9007199254740993LL;
    ValueResult integer = ValueResult::makeInteger(expectedInteger);
    ValuePayloadSnapshot integerPayload = snapshotValuePayload(integer);
    ASSERT_TRUE(suite, integerPayload.payloadKind == ValueResult::Kind::Immediate,
                "integer ValueResult uses Immediate payload");
    ASSERT_EQ(suite, static_cast<int>(ValueResult::ImmediateKind::Integer),
              static_cast<int>(integerPayload.payloadImmediate), "integer payload keeps immediate kind");
    ASSERT_EQ(suite, expectedInteger, integerPayload.payloadIntegerValue, "integer payload remains exact");

    ValueResult local = ValueResult::makeRegister(3, false, ValueResult::AccessKind::Local);
    ValuePayloadSnapshot localPayload = snapshotValuePayload(local);
    ASSERT_TRUE(suite, localPayload.payloadKind == ValueResult::Kind::Register,
                "local ValueResult uses RegisterRef payload");
    ASSERT_EQ(suite, static_cast<int>(ValueResult::AccessKind::Local), static_cast<int>(localPayload.payloadAccess),
              "register payload keeps access");
    ASSERT_EQ(suite, 3, localPayload.payloadReg, "register payload keeps register index");

    ValueResult global = ValueResult::makePendingLoad(ValueResult::AccessKind::Global, -1, 7, -1);
    ValuePayloadSnapshot globalPayload = snapshotValuePayload(global);
    ASSERT_TRUE(suite, globalPayload.payloadKind == ValueResult::Kind::PendingLoad,
                "global read ValueResult uses PendingLoad payload");
    ASSERT_EQ(suite, 7, globalPayload.payloadConstIndex, "pending-load payload keeps constant index");

    ValueResult call = ValueResult::makeMultiRet(ValueResult::AccessKind::Call, 2, 9);
    ValuePayloadSnapshot callPayload = snapshotValuePayload(call);
    ASSERT_TRUE(suite, callPayload.payloadKind == ValueResult::Kind::MultiRet,
                "call ValueResult uses MultiRet payload");
    ASSERT_TRUE(suite, callPayload.payloadIsMultiResult, "multi-ret payload is multi result");
    ASSERT_FALSE(suite, callPayload.payloadIsSingleValue, "multi-ret payload is not a single value");
}

void testValueResultPayloadVisitReadsVariant(TestSuite& suite) {
    ValueResult number = ValueResult::makeNumber(12.5);
    f64 visitedNumber = number.visit(ValueResultVisitor{
        [](const ValueResult::Immediate& immediate) -> f64 {
            return immediate.kind == ValueResult::ImmediateKind::Number ? immediate.numberValue : -1.0;
        },
        [](const auto&) -> f64 { return -1.0; },
    });
    ASSERT_EQ(suite, 12.5, visitedNumber, "payload visit reads the variant number");

    ValueResult call = ValueResult::makeMultiRet(ValueResult::AccessKind::Call, 2, 9);
    i32 visitedBase = call.visit(ValueResultVisitor{
        [](const ValueResult::MultiRet& multi) -> i32 {
            return multi.access == ValueResult::AccessKind::Call ? multi.reg : -1;
        },
        [](const auto&) -> i32 { return -1; },
    });
    ASSERT_EQ(suite, 2, visitedBase, "payload visit reads the multi-ret base");
}

void registerCodegenResultTypeTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest(kSuiteName, "Default Result Type State", testDefaultResultTypeState);
    registry.registerTest(kSuiteName, "PatchList Append And Merge", testPatchListAppendAndMerge);
    registry.registerTest(kSuiteName, "ValueResult Variant Prototype", testValueResultVariantPrototype);
    registry.registerTest(kSuiteName, "ValueResult Payload Visit Reads Variant",
                          testValueResultPayloadVisitReadsVariant);
}
