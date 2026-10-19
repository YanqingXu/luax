#pragma once

/**
 * @file numeric_semantics.hpp
 * @brief Luax 整数与浮点数运算的无未定义行为精确辅助函数
 */

#include "common/lua_error.hpp"
#include "core/value.hpp"

#include <cmath>
#include <limits>

namespace luax::core::VM::numeric {

static_assert(sizeof(LuaInteger) == sizeof(u64), "checked integer semantics require signed 64-bit LuaInteger");

enum class Order { Less, Equal, Greater, Unordered };

[[noreturn]] inline void integerOverflow(StrView operation) {
    throw RuntimeError("integer_overflow: " + OwnedStr(operation), RuntimeFaultKind::IntegerOverflow);
}

[[noreturn]] inline void precisionLoss(StrView operation) {
    throw RuntimeError("precision_loss: " + OwnedStr(operation), RuntimeFaultKind::PrecisionLoss);
}

[[noreturn]] inline void divisionByZero(StrView operation) {
    throw RuntimeError("division_by_zero: " + OwnedStr(operation), RuntimeFaultKind::DivisionByZero);
}

inline LuaInteger checkedAdd(LuaInteger left, LuaInteger right, StrView operation = "integer addition") {
    constexpr LuaInteger minimum = std::numeric_limits<LuaInteger>::min();
    constexpr LuaInteger maximum = std::numeric_limits<LuaInteger>::max();
    if ((right > 0 && left > maximum - right) || (right < 0 && left < minimum - right)) {
        integerOverflow(operation);
    }
    return left + right;
}

inline LuaInteger checkedSub(LuaInteger left, LuaInteger right, StrView operation = "integer subtraction") {
    constexpr LuaInteger minimum = std::numeric_limits<LuaInteger>::min();
    constexpr LuaInteger maximum = std::numeric_limits<LuaInteger>::max();
    if ((right > 0 && left < minimum + right) || (right < 0 && left > maximum + right)) {
        integerOverflow(operation);
    }
    return left - right;
}

inline u64 magnitude(LuaInteger value) noexcept {
    return value < 0 ? static_cast<u64>(-(value + 1)) + 1 : static_cast<u64>(value);
}

inline LuaInteger checkedMul(LuaInteger left, LuaInteger right, StrView operation = "integer multiplication") {
    const bool negative = (left < 0) != (right < 0);
    const u64 leftMagnitude = magnitude(left);
    const u64 rightMagnitude = magnitude(right);
    constexpr u64 minimumMagnitude = u64{1} << 63;
    constexpr u64 maximumMagnitude = minimumMagnitude - 1;
    const u64 limit = negative ? minimumMagnitude : maximumMagnitude;
    if (leftMagnitude != 0 && rightMagnitude > limit / leftMagnitude) {
        integerOverflow(operation);
    }

    const u64 product = leftMagnitude * rightMagnitude;
    if (!negative) {
        return static_cast<LuaInteger>(product);
    }
    if (product == minimumMagnitude) {
        return std::numeric_limits<LuaInteger>::min();
    }
    return -static_cast<LuaInteger>(product);
}

inline LuaInteger checkedNegate(LuaInteger value, StrView operation = "integer negation") {
    if (value == std::numeric_limits<LuaInteger>::min()) {
        integerOverflow(operation);
    }
    return -value;
}

inline LuaInteger floorDivide(LuaInteger left, LuaInteger right) {
    if (right == 0) {
        divisionByZero("integer floor division");
    }
    if (left == std::numeric_limits<LuaInteger>::min() && right == -1) {
        integerOverflow("integer floor division");
    }

    LuaInteger quotient = left / right;
    const LuaInteger remainder = left % right;
    if (remainder != 0 && ((left < 0) != (right < 0))) {
        --quotient;
    }
    return quotient;
}

inline LuaInteger truncateDivide(LuaInteger left, LuaInteger right) {
    if (right == 0) {
        divisionByZero("integer truncating division");
    }
    if (left == std::numeric_limits<LuaInteger>::min() && right == -1) {
        integerOverflow("integer truncating division");
    }
    return left / right;
}

inline LuaInteger truncateModulo(LuaInteger left, LuaInteger right) {
    if (right == 0) {
        divisionByZero("integer truncating remainder");
    }
    if (left == std::numeric_limits<LuaInteger>::min() && right == -1) {
        return 0;
    }
    return left % right;
}

inline LuaInteger floorModulo(LuaInteger left, LuaInteger right) {
    if (right == 0) {
        divisionByZero("integer modulo");
    }
    if (left == std::numeric_limits<LuaInteger>::min() && right == -1) {
        return 0;
    }

    LuaInteger remainder = left % right;
    if (remainder != 0 && ((left < 0) != (right < 0))) {
        remainder += right;
    }
    return remainder;
}

inline bool exactlyRepresentableAsNumber(LuaInteger value) noexcept {
    const LuaNumber number = static_cast<LuaNumber>(value);
    return Value(number).tryGetExactInteger() == Opt<LuaInteger>{value};
}

inline LuaNumber exactNumber(LuaInteger value, StrView operation) {
    if (!exactlyRepresentableAsNumber(value)) {
        precisionLoss(operation);
    }
    return static_cast<LuaNumber>(value);
}

inline Order compareIntegerToNumber(LuaInteger integer, LuaNumber number) noexcept {
    if (std::isnan(number)) {
        return Order::Unordered;
    }
    if (number == std::numeric_limits<LuaNumber>::infinity()) {
        return Order::Less;
    }
    if (number == -std::numeric_limits<LuaNumber>::infinity()) {
        return Order::Greater;
    }

    constexpr LuaNumber lowerBound = -9223372036854775808.0;
    constexpr LuaNumber upperBound = 9223372036854775808.0;
    if (number < lowerBound) {
        return Order::Greater;
    }
    if (number >= upperBound) {
        return Order::Less;
    }

    const LuaNumber truncated = std::trunc(number);
    const LuaInteger numberInteger = static_cast<LuaInteger>(truncated);
    if (integer < numberInteger) {
        return Order::Less;
    }
    if (integer > numberInteger) {
        return Order::Greater;
    }
    if (number > truncated) {
        return Order::Less;
    }
    if (number < truncated) {
        return Order::Greater;
    }
    return Order::Equal;
}

inline Order reverse(Order order) noexcept {
    switch (order) {
    case Order::Less:
        return Order::Greater;
    case Order::Greater:
        return Order::Less;
    case Order::Equal:
    case Order::Unordered:
        return order;
    }
    return Order::Unordered;
}

inline Order compare(const Value& left, const Value& right) noexcept {
    if (left.isInteger() && right.isInteger()) {
        if (left.asInteger() < right.asInteger()) {
            return Order::Less;
        }
        if (left.asInteger() > right.asInteger()) {
            return Order::Greater;
        }
        return Order::Equal;
    }
    if (left.isNumber() && right.isNumber()) {
        if (std::isnan(left.asNumber()) || std::isnan(right.asNumber())) {
            return Order::Unordered;
        }
        if (left.asNumber() < right.asNumber()) {
            return Order::Less;
        }
        if (left.asNumber() > right.asNumber()) {
            return Order::Greater;
        }
        return Order::Equal;
    }
    if (left.isInteger() && right.isNumber()) {
        return compareIntegerToNumber(left.asInteger(), right.asNumber());
    }
    if (left.isNumber() && right.isInteger()) {
        return reverse(compareIntegerToNumber(right.asInteger(), left.asNumber()));
    }
    return Order::Unordered;
}

} // 命名空间 luax::core::VM::numeric
