#pragma once

/**
 * @file numeric_args.hpp
 * @brief 标准库共享的 integer/number 参数与结果规则
 */

#include "common/number_conversion.hpp"
#include "runtime/language_profile.hpp"
#include "vm/numeric_semantics.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <format>
#include <limits>

namespace Lua::StandardNumeric {

enum class IntegerMode : u8 {
    ProfileDefault,
    Exact,
    Truncate,
};

[[nodiscard]] inline bool isStrict(LuaState* state) noexcept {
    return state->getGlobalState().getLanguageProfile() == LanguageProfile::YanGameStrictV1;
}

[[noreturn]] inline void argumentError(LuaState* state, i32 index, StrView functionName, StrView detail) {
    state->error(std::format("bad argument #{} to '{}' ({})", index, functionName, detail).c_str());
}

[[nodiscard]] inline IntegerConversion conversionFor(LuaState* state, IntegerMode mode) noexcept {
    if (mode == IntegerMode::Exact) {
        return IntegerConversion::Exact;
    }
    if (mode == IntegerMode::Truncate) {
        return IntegerConversion::Truncate;
    }
    return isStrict(state) ? IntegerConversion::Exact : IntegerConversion::Truncate;
}

[[nodiscard]] inline const char* conversionDetail(IntegerConversionError error) noexcept {
    switch (error) {
    case IntegerConversionError::NotFinite:
        return "finite number expected";
    case IntegerConversionError::NotIntegral:
        return "integer expected";
    case IntegerConversionError::OutOfRange:
        return "number out of range";
    }
    return "integer expected";
}

[[nodiscard]] inline Opt<LuaNumber> compatibilityStringNumber(LuaState* state, const Value& value) {
    if (isStrict(state) || !value.isString()) {
        return std::nullopt;
    }
    LuaNumber result = 0.0;
    GCString* string = value.asString();
    state->consumeNativeWork(string->getLength());
    if (!luaStringToNumber(string->view(), result, state->getGlobalState().getAllocator())) {
        return std::nullopt;
    }
    return result;
}

/**
 * @brief 获取真正需要 binary64 的参数。
 *
 * integer 仅在可无损表示时转换；否则抛出结构化 precision_loss。
 */
[[nodiscard]] inline LuaNumber number(LuaState* state, i32 index, StrView functionName) {
    const Value& value = state->at(index);
    if (value.isNumber()) {
        return value.asNumber();
    }
    if (value.isInteger()) {
        return VM::numeric::exactNumber(value.asInteger(), "standard-library integer to number conversion");
    }
    if (const Opt<LuaNumber> converted = compatibilityStringNumber(state, value)) {
        return *converted;
    }
    argumentError(state, index, functionName, "number expected");
}

/** @brief 获取完整 int64 参数，不经过 binary64 处理 integer alternative。 */
[[nodiscard]] inline LuaInteger integer(LuaState* state, i32 index, StrView functionName,
                                        IntegerMode mode = IntegerMode::ProfileDefault) {
    const Value& value = state->at(index);
    if (value.isInteger()) {
        return value.asInteger();
    }

    LuaNumber candidate = 0.0;
    if (value.isNumber()) {
        candidate = value.asNumber();
    } else if (const Opt<LuaNumber> converted = compatibilityStringNumber(state, value)) {
        candidate = *converted;
    } else {
        argumentError(state, index, functionName, "integer expected");
    }

    const auto converted = checkedLuaInteger64(candidate, conversionFor(state, mode));
    if (!converted) {
        argumentError(state, index, functionName, conversionDetail(converted.error()));
    }
    return *converted;
}

/** @brief 获取只能由 integer alternative 提供的参数。 */
[[nodiscard]] inline LuaInteger strictInteger(LuaState* state, i32 index, StrView functionName) {
    const Value& value = state->at(index);
    if (!value.isInteger()) {
        argumentError(state, index, functionName, "integer value expected");
    }
    return value.asInteger();
}

[[nodiscard]] inline i32 integer32(LuaState* state, i32 index, StrView functionName,
                                   IntegerMode mode = IntegerMode::ProfileDefault) {
    const LuaInteger result = integer(state, index, functionName, mode);
    if (result < std::numeric_limits<i32>::min() || result > std::numeric_limits<i32>::max()) {
        argumentError(state, index, functionName, "number out of range");
    }
    return static_cast<i32>(result);
}

/** @brief 离散标准库结果在 strict 中保持 integer，compat 中保持 Lua 5.1 number。 */
inline void pushDiscrete(LuaState* state, LuaInteger value) {
    if (isStrict(state) || !VM::numeric::exactlyRepresentableAsNumber(value)) {
        state->pushValue(Value(value));
    } else {
        state->pushNumber(static_cast<LuaNumber>(value));
    }
}

[[nodiscard]] inline Value discreteValue(LuaState* state, LuaInteger value) {
    return isStrict(state) || !VM::numeric::exactlyRepresentableAsNumber(value) ? Value(value)
                                                                                : Value(static_cast<LuaNumber>(value));
}

struct NumericText {
    std::array<char, 64> buffer{};
    StrView view;
};

[[nodiscard]] inline bool text(const Value& value, NumericText& output) {
    if (value.isString()) {
        output.view = value.asString()->view();
        return true;
    }
    if (value.isInteger()) {
        const auto result =
            std::to_chars(output.buffer.data(), output.buffer.data() + output.buffer.size(), value.asInteger());
        if (result.ec != std::errc{}) {
            throw RuntimeError("failed to format Luax integer");
        }
        output.view = StrView(output.buffer.data(), static_cast<usize>(result.ptr - output.buffer.data()));
        return true;
    }
    if (value.isNumber()) {
        output.view = luaNumberToView(value.asNumber(), output.buffer);
        return true;
    }
    return false;
}

} // namespace Lua::StandardNumeric
