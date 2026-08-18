/**
 * @file math_library.cpp
 * @brief Complete strict-profile math library built on typed native frames.
 */

#include "stdlib/math_library.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_call.hpp"
#include "stdlib/native_function.hpp"
#include "vm/numeric_semantics.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace Lua {
namespace {

constexpr LuaNumber Pi = std::numbers::pi_v<LuaNumber>;

[[noreturn]] void argumentError(usize index, StrView functionName, StrView detail) {
    throw RuntimeError(badArgumentMessage(index, functionName, detail));
}

void requireArguments(const NativeArgumentReader& arguments, usize count, StrView name) {
    if (arguments.size() < count) {
        Str message("math.");
        message.append(name.data(), name.size());
        message += ": expected ";
        message += integerToStr(count);
        message += " argument(s), got ";
        message += integerToStr(arguments.size());
        throw RuntimeError(message);
    }
}

[[nodiscard]] LuaNumber numberArgument(const NativeArgumentReader& arguments, usize index, StrView name) {
    requireArguments(arguments, index + 1, name);
    const Value& value = arguments.value(index);
    if (value.isNumber()) {
        return value.asNumber();
    }
    if (value.isInteger()) {
        return VM::numeric::exactNumber(value.asInteger(), "standard-library integer to number conversion");
    }
    argumentError(index, name, "number expected");
}

[[nodiscard]] LuaInteger integerArgument(const NativeArgumentReader& arguments, usize index, StrView name) {
    requireArguments(arguments, index + 1, name);
    if (const Opt<LuaInteger> value = arguments.value(index).tryGetExactInteger()) {
        return *value;
    }
    argumentError(index, name, "integer expected");
}

[[nodiscard]] i32 integer32Argument(const NativeArgumentReader& arguments, usize index, StrView name) {
    const LuaInteger value = integerArgument(arguments, index, name);
    if (value < std::numeric_limits<i32>::min() || value > std::numeric_limits<i32>::max()) {
        argumentError(index, name, "number out of range");
    }
    return static_cast<i32>(value);
}

[[nodiscard]] Value numericArgument(const NativeArgumentReader& arguments, usize index, StrView name) {
    requireArguments(arguments, index + 1, name);
    const Value& value = arguments.value(index);
    if (!value.isNumeric()) {
        argumentError(index, name, "number expected");
    }
    return value;
}

void mathAbs(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "abs");
    const Value& value = arguments.value(0);
    if (value.isInteger()) {
        frame.results().addInteger(value.asInteger() < 0 ? VM::numeric::checkedNegate(value.asInteger(), "math.abs")
                                                         : value.asInteger());
        return;
    }
    frame.results().addNumber(std::abs(numberArgument(arguments, 0, "abs")));
}

void mathFloor(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "floor");
    if (arguments.value(0).isInteger()) {
        frame.results().addValue(arguments.value(0));
        return;
    }
    frame.results().addNumber(std::floor(numberArgument(arguments, 0, "floor")));
}

void mathCeil(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "ceil");
    if (arguments.value(0).isInteger()) {
        frame.results().addValue(arguments.value(0));
        return;
    }
    frame.results().addNumber(std::ceil(numberArgument(arguments, 0, "ceil")));
}

void mathSqrt(NativeCallFrame& frame) {
    frame.results().addNumber(std::sqrt(numberArgument(frame.arguments(), 0, "sqrt")));
}

void mathPow(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    frame.results().addNumber(std::pow(numberArgument(arguments, 0, "pow"), numberArgument(arguments, 1, "pow")));
}

void mathFmod(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "fmod");
    if (arguments.value(0).isInteger() && arguments.value(1).isInteger()) {
        frame.results().addInteger(
            VM::numeric::truncateModulo(arguments.value(0).asInteger(), arguments.value(1).asInteger()));
        return;
    }
    frame.results().addNumber(std::fmod(numberArgument(arguments, 0, "fmod"), numberArgument(arguments, 1, "fmod")));
}

void mathMod(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "mod");
    if (arguments.value(0).isInteger() && arguments.value(1).isInteger()) {
        frame.results().addInteger(
            VM::numeric::floorModulo(arguments.value(0).asInteger(), arguments.value(1).asInteger()));
        return;
    }
    const LuaNumber left = numberArgument(arguments, 0, "mod");
    const LuaNumber right = numberArgument(arguments, 1, "mod");
    frame.results().addNumber(left - std::floor(left / right) * right);
}

void mathModf(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "modf");
    if (arguments.value(0).isInteger()) {
        frame.results().addValue(arguments.value(0));
        frame.results().addNumber(0.0);
        return;
    }
    LuaNumber integral = 0.0;
    const LuaNumber fractional = std::modf(numberArgument(arguments, 0, "modf"), &integral);
    frame.results().addNumber(integral);
    frame.results().addNumber(fractional);
}

void mathSin(NativeCallFrame& frame) {
    frame.results().addNumber(std::sin(numberArgument(frame.arguments(), 0, "sin")));
}

void mathCos(NativeCallFrame& frame) {
    frame.results().addNumber(std::cos(numberArgument(frame.arguments(), 0, "cos")));
}

void mathTan(NativeCallFrame& frame) {
    frame.results().addNumber(std::tan(numberArgument(frame.arguments(), 0, "tan")));
}

void mathSinh(NativeCallFrame& frame) {
    frame.results().addNumber(std::sinh(numberArgument(frame.arguments(), 0, "sinh")));
}

void mathCosh(NativeCallFrame& frame) {
    frame.results().addNumber(std::cosh(numberArgument(frame.arguments(), 0, "cosh")));
}

void mathTanh(NativeCallFrame& frame) {
    frame.results().addNumber(std::tanh(numberArgument(frame.arguments(), 0, "tanh")));
}

void mathAsin(NativeCallFrame& frame) {
    frame.results().addNumber(std::asin(numberArgument(frame.arguments(), 0, "asin")));
}

void mathAcos(NativeCallFrame& frame) {
    frame.results().addNumber(std::acos(numberArgument(frame.arguments(), 0, "acos")));
}

void mathAtan(NativeCallFrame& frame) {
    frame.results().addNumber(std::atan(numberArgument(frame.arguments(), 0, "atan")));
}

void mathAtan2(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    frame.results().addNumber(std::atan2(numberArgument(arguments, 0, "atan2"), numberArgument(arguments, 1, "atan2")));
}

void mathExp(NativeCallFrame& frame) {
    frame.results().addNumber(std::exp(numberArgument(frame.arguments(), 0, "exp")));
}

void mathLog(NativeCallFrame& frame) {
    frame.results().addNumber(std::log(numberArgument(frame.arguments(), 0, "log")));
}

void mathLog10(NativeCallFrame& frame) {
    frame.results().addNumber(std::log10(numberArgument(frame.arguments(), 0, "log10")));
}

void mathLdexp(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    frame.results().addNumber(
        std::ldexp(numberArgument(arguments, 0, "ldexp"), integer32Argument(arguments, 1, "ldexp")));
}

void mathFrexp(NativeCallFrame& frame) {
    i32 exponent = 0;
    const LuaNumber mantissa = std::frexp(numberArgument(frame.arguments(), 0, "frexp"), &exponent);
    frame.results().addNumber(mantissa);
    frame.results().addInteger(exponent);
}

void mathMin(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "min");
    frame.consumeNativeWork(arguments.size());
    Value selected = numericArgument(arguments, 0, "min");
    for (usize index = 1; index < arguments.size(); ++index) {
        const Value candidate = numericArgument(arguments, index, "min");
        if (VM::numeric::compare(candidate, selected) == VM::numeric::Order::Less) {
            selected = candidate;
        }
    }
    frame.results().addValue(selected);
}

void mathMax(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "max");
    frame.consumeNativeWork(arguments.size());
    Value selected = numericArgument(arguments, 0, "max");
    for (usize index = 1; index < arguments.size(); ++index) {
        const Value candidate = numericArgument(arguments, index, "max");
        if (VM::numeric::compare(selected, candidate) == VM::numeric::Order::Less) {
            selected = candidate;
        }
    }
    frame.results().addValue(selected);
}

void mathRandom(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    frame.consumeNativeWork();
    if (arguments.size() == 0) {
        frame.results().addNumber(frame.randomUnitInterval());
        return;
    }
    if (arguments.size() == 1) {
        const LuaInteger upper = integerArgument(arguments, 0, "random");
        if (upper < 1) {
            throw RuntimeError("math.random: interval is empty");
        }
        frame.results().addInteger(static_cast<LuaInteger>(frame.randomBounded(static_cast<u64>(upper))) + 1);
        return;
    }

    const LuaInteger lower = integerArgument(arguments, 0, "random");
    const LuaInteger upper = integerArgument(arguments, 1, "random");
    if (lower > upper) {
        throw RuntimeError("math.random: interval is empty");
    }
    const u64 span = static_cast<u64>(upper) - static_cast<u64>(lower) + 1U;
    const u64 offset = span == 0 ? frame.nextRandomU64() : frame.randomBounded(span);
    frame.results().addInteger(std::bit_cast<LuaInteger>(static_cast<u64>(lower) + offset));
}

void mathRandomSeed(NativeCallFrame& frame) {
    frame.seedRandom(static_cast<u64>(integerArgument(frame.arguments(), 0, "randomseed")));
}

void mathDeg(NativeCallFrame& frame) {
    frame.results().addNumber(numberArgument(frame.arguments(), 0, "deg") * 180.0 / Pi);
}

void mathRad(NativeCallFrame& frame) {
    frame.results().addNumber(numberArgument(frame.arguments(), 0, "rad") * Pi / 180.0);
}

constexpr std::array<std::pair<StrView, NativeFunction>, 29> MathFunctions{{
    {"abs", mathAbs},     {"floor", mathFloor},   {"ceil", mathCeil},
    {"sqrt", mathSqrt},   {"pow", mathPow},       {"fmod", mathFmod},
    {"mod", mathMod},     {"modf", mathModf},     {"sin", mathSin},
    {"cos", mathCos},     {"tan", mathTan},       {"sinh", mathSinh},
    {"cosh", mathCosh},   {"tanh", mathTanh},     {"asin", mathAsin},
    {"acos", mathAcos},   {"atan", mathAtan},     {"atan2", mathAtan2},
    {"exp", mathExp},     {"log", mathLog},       {"log10", mathLog10},
    {"ldexp", mathLdexp}, {"frexp", mathFrexp},   {"min", mathMin},
    {"max", mathMax},     {"random", mathRandom}, {"randomseed", mathRandomSeed},
    {"deg", mathDeg},     {"rad", mathRad},
}};

void registerFunction(LuaState& state, Table& environment, Table& library, StrView name, NativeFunction callback) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Function* function = gc.createRoot<Function>(callback);
    try {
        function->setEnv(&environment);
        library.set(Value(global.getStringPool().intern(name)), Value(function));
    } catch (...) {
        gc.removeRoot(function);
        throw;
    }
    gc.removeRoot(function);
}

} // namespace

void installMathLibrary(LuaState& state, Table& environment) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        environment.set(Value(global.getStringPool().intern("math")), Value(library));
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);

    for (const auto& [name, callback] : MathFunctions) {
        registerFunction(state, environment, *library, name, callback);
    }
    library->set(Value(global.getStringPool().intern("pi")), Value(Pi));
    library->set(Value(global.getStringPool().intern("huge")), Value(std::numeric_limits<LuaNumber>::infinity()));
}

} // namespace Lua
