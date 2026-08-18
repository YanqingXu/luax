/**
 * @file test_value.cpp
 * @brief Value类单元测试
 *
 * @author Lua C++ Project
 * @date 2025-11-14
 */

#include "../framework/test_framework.hpp"
#include "core/value.hpp"
#include "core/gc_string.hpp"
#include "core/string_pool.hpp"

#include <limits>

using namespace Lua;
using namespace LuaTest;

void testValueBasicTypes(TestSuite& suite) {
    // Test 1: Nil value
    Value nilVal;
    ASSERT_TRUE(suite, nilVal.isNil(), "Nil value creation");

    // Test 2: Boolean value
    Value boolVal(true);
    ASSERT_TRUE(suite, boolVal.isBoolean() && boolVal.asBoolean() == true, "Boolean value creation");

    // Test 3: Number value
    Value numVal(3.14);
    ASSERT_TRUE(suite, numVal.isNumber() && numVal.asNumber() == 3.14, "Number value creation");

    // Test 4: Integer value
    Value intVal(static_cast<LuaInteger>(42));
    ASSERT_TRUE(suite, intVal.isInteger() && !intVal.isNumber() && intVal.isNumeric() && intVal.asInteger() == 42,
                "Integer value creation preserves a distinct exact type");
}

void testValueTypeChecking(TestSuite& suite) {
    Value numVal(3.14);

    // Test 1: Type checking
    ASSERT_EQ(suite, ValueType::Number, numVal.getType(), "Type checking");

    // Test 2: Safe value access
    auto maybeNum = numVal.tryGetNumber();
    ASSERT_TRUE(suite, maybeNum.has_value() && maybeNum.value() == 3.14, "Safe value access");
}

void testValueLuaTruthSemantics(TestSuite& suite) {
    Value nilVal;
    Value falseVal(false);
    Value zeroVal(0.0);

    // Test 1: Nil is false
    ASSERT_TRUE(suite, nilVal.isFalse(), "Nil is false");

    // Test 2: false is false
    ASSERT_TRUE(suite, falseVal.isFalse(), "false is false");

    // Test 3: 0 is true (Lua semantics)
    ASSERT_TRUE(suite, zeroVal.isTrue(), "0 is true in Lua");
}

void testValueEquality(TestSuite& suite) {
    Value num1(42.0);
    Value num2(42.0);
    Value num3(43.0);

    // Test 1: Same values are equal
    ASSERT_TRUE(suite, num1 == num2, "Same values are equal");

    // Test 2: Different values are not equal
    ASSERT_TRUE(suite, num1 != num3, "Different values are not equal");

    constexpr LuaInteger twoTo53 = 9'007'199'254'740'992LL;
    Value exactInteger(twoTo53);
    Value sameNumber(static_cast<LuaNumber>(twoTo53));
    Value adjacentInteger(twoTo53 + 1);
    ASSERT_TRUE(suite, exactInteger == sameNumber && sameNumber == exactInteger,
                "Mixed numeric equality accepts an exactly representable integer");
    ASSERT_TRUE(suite, adjacentInteger != sameNumber && sameNumber != adjacentInteger,
                "Mixed numeric equality does not round integers above 2^53");
    ASSERT_TRUE(suite, Value(static_cast<LuaInteger>(0)) == Value(-0.0),
                "Integer zero compares equal to negative floating zero");

    Value minimum(std::numeric_limits<LuaInteger>::min());
    Value maximum(std::numeric_limits<LuaInteger>::max());
    ASSERT_TRUE(suite,
                minimum.asInteger() == std::numeric_limits<LuaInteger>::min() &&
                    maximum.asInteger() == std::numeric_limits<LuaInteger>::max(),
                "INT64_MIN and INT64_MAX remain bit-exact");
    ASSERT_TRUE(suite, minimum == Value(static_cast<LuaNumber>(std::numeric_limits<LuaInteger>::min())),
                "INT64_MIN compares equal to its exact floating representation");
    ASSERT_TRUE(suite, maximum != Value(static_cast<LuaNumber>(std::numeric_limits<LuaInteger>::max())),
                "INT64_MAX does not alias the rounded 2^63 floating value");
    ASSERT_TRUE(suite, Value(static_cast<LuaInteger>(0)) != Value(std::numeric_limits<LuaNumber>::infinity()) &&
                           Value(static_cast<LuaInteger>(0)) != Value(std::numeric_limits<LuaNumber>::quiet_NaN()),
                "Non-finite numbers never compare equal to integers");
}

void testValueToString(TestSuite& suite) {
    Value numVal(3.14);
    Value boolVal(true);
    Value nilVal;
    Value intVal(std::numeric_limits<LuaInteger>::min());

    // Test 1: Number toString
    std::string numStr = numVal.toString();
    ASSERT_TRUE(suite, !numStr.empty(), "Number toString");

    // Test 2: Boolean toString
    std::string boolStr = boolVal.toString();
    ASSERT_TRUE(suite, boolStr == "true", "Boolean toString");

    // Test 3: Nil toString
    std::string nilStr = nilVal.toString();
    ASSERT_TRUE(suite, nilStr == "nil", "Nil toString");

    ASSERT_TRUE(suite, intVal.toString() == "-9223372036854775808", "Integer toString is exact");

    const Value tagged(TaggedScalar{TypeTag{17, 3}, std::numeric_limits<u64>::max()});
    ASSERT_TRUE(suite, tagged.toString() == "tagged_scalar<17@3>:0xffffffffffffffff",
                "TaggedScalar toString preserves its tag, version, and all bits");
}

void testTaggedScalarIdentity(TestSuite& suite) {
    const Value first(TaggedScalar{TypeTag{1, 1}, std::numeric_limits<u64>::max()});
    const Value same(TaggedScalar{TypeTag{1, 1}, std::numeric_limits<u64>::max()});
    const Value otherBits(TaggedScalar{TypeTag{1, 1}, std::numeric_limits<u64>::max() - 1});
    const Value otherType(TaggedScalar{TypeTag{2, 1}, std::numeric_limits<u64>::max()});
    const Value otherVersion(TaggedScalar{TypeTag{1, 2}, std::numeric_limits<u64>::max()});

    ASSERT_TRUE(suite, first.isTaggedScalar() && first.getType() == ValueType::TaggedScalar,
                "TaggedScalar has a distinct Value type");
    ASSERT_TRUE(suite, first == same && first != otherBits && first != otherType && first != otherVersion,
                "TaggedScalar identity contains tag, version, and uint64 bits");
    ASSERT_TRUE(suite, !first.isNumeric() && !first.tryGetExactInteger().has_value(),
                "TaggedScalar never participates in numeric conversion");
}

void testValueStringType(TestSuite& suite) {
    // 使用StringPool创建字符串（推荐方式）
    StringPool& pool = StringPool::getInstance();
    GCString* str = pool.intern("Hello, Lua!");
    Value strVal(str);

    // Test 1: String value creation
    ASSERT_TRUE(suite, strVal.isString(), "String value creation");

    // Test 2: String value access
    ASSERT_TRUE(suite, strVal.asString() == str, "String value access");

    // 注意：由StringPool管理，不需要手动delete
}

void registerValueTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest("Value", "Basic Types", testValueBasicTypes);
    registry.registerTest("Value", "Type Checking", testValueTypeChecking);
    registry.registerTest("Value", "Lua Truth Semantics", testValueLuaTruthSemantics);
    registry.registerTest("Value", "Equality", testValueEquality);
    registry.registerTest("Value", "ToString", testValueToString);
    registry.registerTest("Value", "Tagged Scalar Identity", testTaggedScalarIdentity);
    registry.registerTest("Value", "String Type", testValueStringType);
}
