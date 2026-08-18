/**
 * @file integer_library.cpp
 * @brief Complete product integer library implemented on typed native call frames.
 */

#include "stdlib/integer_library.hpp"

#include "common/lua_error.hpp"
#include "common/number_conversion.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_call.hpp"
#include "stdlib/native_function.hpp"
#include "vm/numeric_semantics.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <functional>
#include <limits>
#include <utility>

namespace Lua {
namespace {

static_assert(sizeof(LuaInteger) == sizeof(u64));

[[noreturn]] void argumentError(usize index, StrView functionName, StrView detail) {
    throw RuntimeError(std::format("bad argument #{} to '{}' ({})", index + 1, functionName, detail));
}

void requireArguments(const NativeArgumentReader& arguments, usize count, StrView name) {
    if (arguments.size() < count) {
        throw RuntimeError("integer." + Str(name) + ": missing argument");
    }
}

[[nodiscard]] LuaInteger strictInteger(const NativeArgumentReader& arguments, usize index, StrView functionName) {
    const Value& value = arguments.value(index);
    if (!value.isInteger()) {
        argumentError(index, functionName, "integer value expected");
    }
    return value.asInteger();
}

[[nodiscard]] i32 exactInteger32(const NativeArgumentReader& arguments, usize index, StrView functionName) {
    const Value& value = arguments.value(index);
    LuaInteger converted = 0;
    if (value.isInteger()) {
        converted = value.asInteger();
    } else if (value.isNumber()) {
        const auto result = checkedLuaInteger64(value.asNumber(), IntegerConversion::Exact);
        if (!result) {
            switch (result.error()) {
            case IntegerConversionError::NotFinite:
                argumentError(index, functionName, "finite number expected");
            case IntegerConversionError::NotIntegral:
                argumentError(index, functionName, "integer expected");
            case IntegerConversionError::OutOfRange:
                argumentError(index, functionName, "number out of range");
            }
            argumentError(index, functionName, "integer expected");
        }
        converted = *result;
    } else {
        argumentError(index, functionName, "integer expected");
    }
    if (converted < std::numeric_limits<i32>::min() || converted > std::numeric_limits<i32>::max()) {
        argumentError(index, functionName, "number out of range");
    }
    return static_cast<i32>(converted);
}

[[nodiscard]] u64 integerBits(LuaInteger value) noexcept {
    return std::bit_cast<u64>(value);
}

[[nodiscard]] LuaInteger fromBits(u64 value) noexcept {
    return std::bit_cast<LuaInteger>(value);
}

void integerCreate(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "create");
    const Value& value = arguments.value(0);
    if (value.isInteger()) {
        frame.results().addValue(value);
    } else if (value.isNumber()) {
        if (const auto converted = checkedLuaInteger64(value.asNumber(), IntegerConversion::Exact)) {
            frame.results().addInteger(*converted);
        } else {
            frame.results().addNil();
        }
    } else {
        frame.results().addNil();
    }
}

void integerFromString(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "fromstring");
    if (!arguments.value(0).isString()) {
        argumentError(0, "integer.fromstring", "string expected");
    }
    const bool hasBase = arguments.size() >= 2;
    const i32 base = hasBase ? exactInteger32(arguments, 1, "integer.fromstring") : 0;
    if (hasBase && (base < 2 || base > 36)) {
        argumentError(1, "integer.fromstring", "base out of range");
    }
    GCString* string = arguments.value(0).asString();
    frame.consumeNativeWork(string->getLength());
    if (const Opt<LuaInteger> result = parseLuaInteger(string->view(), base)) {
        frame.results().addInteger(*result);
    } else {
        frame.results().addNil();
    }
}

void integerToNumber(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "tonumber");
    frame.results().addNumber(
        VM::numeric::exactNumber(strictInteger(arguments, 0, "integer.tonumber"), "integer.tonumber"));
}

void integerNeg(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "neg");
    frame.results().addInteger(VM::numeric::checkedNegate(strictInteger(arguments, 0, "integer.neg")));
}

template <LuaInteger (*Operation)(LuaInteger, LuaInteger, StrView)>
void checkedBinary(NativeCallFrame& frame, StrView name) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, name.substr(8));
    frame.results().addInteger(Operation(strictInteger(arguments, 0, name), strictInteger(arguments, 1, name), name));
}

void integerAdd(NativeCallFrame& frame) {
    checkedBinary<VM::numeric::checkedAdd>(frame, "integer.add");
}
void integerSub(NativeCallFrame& frame) {
    checkedBinary<VM::numeric::checkedSub>(frame, "integer.sub");
}
void integerMul(NativeCallFrame& frame) {
    checkedBinary<VM::numeric::checkedMul>(frame, "integer.mul");
}

template <LuaInteger (*Operation)(LuaInteger, LuaInteger)> void integerBinary(NativeCallFrame& frame, StrView name) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, name.substr(8));
    frame.results().addInteger(Operation(strictInteger(arguments, 0, name), strictInteger(arguments, 1, name)));
}

void integerDiv(NativeCallFrame& frame) {
    integerBinary<VM::numeric::truncateDivide>(frame, "integer.div");
}
void integerFloorDiv(NativeCallFrame& frame) {
    integerBinary<VM::numeric::floorDivide>(frame, "integer.idiv");
}
void integerRem(NativeCallFrame& frame) {
    integerBinary<VM::numeric::truncateModulo>(frame, "integer.rem");
}
void integerMod(NativeCallFrame& frame) {
    integerBinary<VM::numeric::floorModulo>(frame, "integer.mod");
}

void integerUnsignedDiv(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "udiv");
    const u64 left = integerBits(strictInteger(arguments, 0, "integer.udiv"));
    const u64 right = integerBits(strictInteger(arguments, 1, "integer.udiv"));
    if (right == 0) {
        VM::numeric::divisionByZero("integer unsigned division");
    }
    frame.results().addInteger(fromBits(left / right));
}

void integerUnsignedRem(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "urem");
    const u64 left = integerBits(strictInteger(arguments, 0, "integer.urem"));
    const u64 right = integerBits(strictInteger(arguments, 1, "integer.urem"));
    if (right == 0) {
        VM::numeric::divisionByZero("integer unsigned remainder");
    }
    frame.results().addInteger(fromBits(left % right));
}

template <typename Compare>
void integerCompare(NativeCallFrame& frame, StrView name, Compare compare, bool unsignedValues = false) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, name);
    const LuaInteger left = strictInteger(arguments, 0, "integer comparison");
    const LuaInteger right = strictInteger(arguments, 1, "integer comparison");
    frame.results().addBoolean(unsignedValues ? compare(integerBits(left), integerBits(right)) : compare(left, right));
}

void integerLt(NativeCallFrame& frame) {
    integerCompare(frame, "lt", std::less<>{});
}
void integerLe(NativeCallFrame& frame) {
    integerCompare(frame, "le", std::less_equal<>{});
}
void integerGt(NativeCallFrame& frame) {
    integerCompare(frame, "gt", std::greater<>{});
}
void integerGe(NativeCallFrame& frame) {
    integerCompare(frame, "ge", std::greater_equal<>{});
}
void integerUlt(NativeCallFrame& frame) {
    integerCompare(frame, "ult", std::less<>{}, true);
}
void integerUle(NativeCallFrame& frame) {
    integerCompare(frame, "ule", std::less_equal<>{}, true);
}
void integerUgt(NativeCallFrame& frame) {
    integerCompare(frame, "ugt", std::greater<>{}, true);
}
void integerUge(NativeCallFrame& frame) {
    integerCompare(frame, "uge", std::greater_equal<>{}, true);
}

void integerMin(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "min");
    LuaInteger result = strictInteger(arguments, 0, "integer.min");
    for (usize index = 1; index < arguments.size(); ++index) {
        result = std::min(result, strictInteger(arguments, index, "integer.min"));
    }
    frame.results().addInteger(result);
}

void integerMax(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "max");
    LuaInteger result = strictInteger(arguments, 0, "integer.max");
    for (usize index = 1; index < arguments.size(); ++index) {
        result = std::max(result, strictInteger(arguments, index, "integer.max"));
    }
    frame.results().addInteger(result);
}

void integerClamp(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 3, "clamp");
    const LuaInteger value = strictInteger(arguments, 0, "integer.clamp");
    const LuaInteger minimum = strictInteger(arguments, 1, "integer.clamp");
    const LuaInteger maximum = strictInteger(arguments, 2, "integer.clamp");
    if (minimum > maximum) {
        argumentError(2, "integer.clamp", "max must be greater than or equal to min");
    }
    frame.results().addInteger(std::clamp(value, minimum, maximum));
}

template <typename Combine> void integerFold(NativeCallFrame& frame, StrView name, u64 initial, Combine combine) {
    const NativeArgumentReader& arguments = frame.arguments();
    u64 result = initial;
    for (usize index = 0; index < arguments.size(); ++index) {
        result = combine(result, integerBits(strictInteger(arguments, index, name)));
    }
    frame.results().addInteger(fromBits(result));
}

void integerBand(NativeCallFrame& frame) {
    integerFold(frame, "integer.band", std::numeric_limits<u64>::max(), std::bit_and<u64>{});
}
void integerBor(NativeCallFrame& frame) {
    integerFold(frame, "integer.bor", 0, std::bit_or<u64>{});
}
void integerBxor(NativeCallFrame& frame) {
    integerFold(frame, "integer.bxor", 0, std::bit_xor<u64>{});
}
void integerBnot(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "bnot");
    frame.results().addInteger(fromBits(~integerBits(strictInteger(arguments, 0, "integer.bnot"))));
}
void integerBtest(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    u64 result = std::numeric_limits<u64>::max();
    for (usize index = 0; index < arguments.size(); ++index) {
        result &= integerBits(strictInteger(arguments, index, "integer.btest"));
    }
    frame.results().addBoolean(result != 0);
}

[[nodiscard]] u64 logicalShift(u64 value, LuaInteger shift, bool left) noexcept {
    if (shift >= 0) {
        const u64 count = static_cast<u64>(shift);
        return count >= 64 ? 0 : (left ? value << count : value >> count);
    }
    const u64 count = VM::numeric::magnitude(shift);
    return count >= 64 ? 0 : (left ? value >> count : value << count);
}

void integerLshift(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "lshift");
    frame.results().addInteger(fromBits(logicalShift(integerBits(strictInteger(arguments, 0, "integer.lshift")),
                                                     strictInteger(arguments, 1, "integer.lshift"), true)));
}
void integerRshift(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "rshift");
    frame.results().addInteger(fromBits(logicalShift(integerBits(strictInteger(arguments, 0, "integer.rshift")),
                                                     strictInteger(arguments, 1, "integer.rshift"), false)));
}
void integerArshift(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "arshift");
    const LuaInteger value = strictInteger(arguments, 0, "integer.arshift");
    const LuaInteger shift = strictInteger(arguments, 1, "integer.arshift");
    if (shift < 0) {
        frame.results().addInteger(fromBits(logicalShift(integerBits(value), shift, false)));
    } else {
        const u64 count = static_cast<u64>(shift);
        if (count >= 64) {
            frame.results().addInteger(value < 0 ? LuaInteger{-1} : LuaInteger{0});
        } else {
            u64 result = integerBits(value) >> count;
            if (value < 0 && count != 0) {
                result |= std::numeric_limits<u64>::max() << (64U - static_cast<unsigned>(count));
            }
            frame.results().addInteger(fromBits(result));
        }
    }
}

void integerLrotate(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "lrotate");
    const u64 value = integerBits(strictInteger(arguments, 0, "integer.lrotate"));
    const int count = static_cast<int>(integerBits(strictInteger(arguments, 1, "integer.lrotate")) & 63U);
    frame.results().addInteger(fromBits(std::rotl(value, count)));
}
void integerRrotate(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "rrotate");
    const u64 value = integerBits(strictInteger(arguments, 0, "integer.rrotate"));
    const int count = static_cast<int>(integerBits(strictInteger(arguments, 1, "integer.rrotate")) & 63U);
    frame.results().addInteger(fromBits(std::rotr(value, count)));
}

struct BitField {
    unsigned first;
    unsigned width;
};

BitField bitField(const NativeArgumentReader& arguments, usize firstIndex, usize widthIndex, StrView functionName) {
    const LuaInteger first = strictInteger(arguments, firstIndex, functionName);
    const LuaInteger width = arguments.size() > widthIndex ? strictInteger(arguments, widthIndex, functionName) : 1;
    if (first < 0 || first > 63) {
        argumentError(firstIndex, functionName, "field must be in [0, 63]");
    }
    if (width <= 0 || width > 64 - first) {
        argumentError(widthIndex, functionName, "field width out of range");
    }
    return {static_cast<unsigned>(first), static_cast<unsigned>(width)};
}

[[nodiscard]] u64 lowMask(unsigned width) noexcept {
    return width == 64 ? std::numeric_limits<u64>::max() : (u64{1} << width) - 1U;
}

void integerExtract(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "extract");
    const u64 value = integerBits(strictInteger(arguments, 0, "integer.extract"));
    const BitField field = bitField(arguments, 1, 2, "integer.extract");
    frame.results().addInteger(fromBits((value >> field.first) & lowMask(field.width)));
}
void integerReplace(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 3, "replace");
    const u64 value = integerBits(strictInteger(arguments, 0, "integer.replace"));
    const u64 replacement = integerBits(strictInteger(arguments, 1, "integer.replace"));
    const BitField field = bitField(arguments, 2, 3, "integer.replace");
    const u64 mask = lowMask(field.width);
    const u64 shiftedMask = mask << field.first;
    frame.results().addInteger(fromBits((value & ~shiftedMask) | ((replacement & mask) << field.first)));
}

void integerCountLeadingZeros(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "countlz");
    frame.results().addInteger(
        static_cast<LuaInteger>(std::countl_zero(integerBits(strictInteger(arguments, 0, "integer.countlz")))));
}
void integerCountTrailingZeros(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "countrz");
    frame.results().addInteger(
        static_cast<LuaInteger>(std::countr_zero(integerBits(strictInteger(arguments, 0, "integer.countrz")))));
}
void integerByteSwap(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "byteswap");
    frame.results().addInteger(fromBits(std::byteswap(integerBits(strictInteger(arguments, 0, "integer.byteswap")))));
}

constexpr std::array<std::pair<StrView, NativeFunction>, 39> IntegerFunctions{{
    {"create", integerCreate},
    {"fromstring", integerFromString},
    {"tonumber", integerToNumber},
    {"neg", integerNeg},
    {"add", integerAdd},
    {"sub", integerSub},
    {"mul", integerMul},
    {"div", integerDiv},
    {"idiv", integerFloorDiv},
    {"rem", integerRem},
    {"mod", integerMod},
    {"udiv", integerUnsignedDiv},
    {"urem", integerUnsignedRem},
    {"min", integerMin},
    {"max", integerMax},
    {"clamp", integerClamp},
    {"band", integerBand},
    {"bor", integerBor},
    {"bxor", integerBxor},
    {"bnot", integerBnot},
    {"btest", integerBtest},
    {"lt", integerLt},
    {"le", integerLe},
    {"gt", integerGt},
    {"ge", integerGe},
    {"ult", integerUlt},
    {"ule", integerUle},
    {"ugt", integerUgt},
    {"uge", integerUge},
    {"lshift", integerLshift},
    {"rshift", integerRshift},
    {"arshift", integerArshift},
    {"lrotate", integerLrotate},
    {"rrotate", integerRrotate},
    {"extract", integerExtract},
    {"replace", integerReplace},
    {"countlz", integerCountLeadingZeros},
    {"countrz", integerCountTrailingZeros},
    {"byteswap", integerByteSwap},
}};

void registerFunction(LuaState& state, Table& environment, Table& library, StrView name, NativeFunction callback) {
    auto& global = state.getGlobalState();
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

void installIntegerLibrary(LuaState& state, Table& environment) {
    auto& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        environment.set(Value(global.getStringPool().intern("integer")), Value(library));
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);

    for (const auto& [name, callback] : IntegerFunctions) {
        registerFunction(state, environment, *library, name, callback);
    }
    library->set(Value(global.getStringPool().intern("maxsigned")), Value(std::numeric_limits<LuaInteger>::max()));
    library->set(Value(global.getStringPool().intern("minsigned")), Value(std::numeric_limits<LuaInteger>::min()));
}

} // namespace Lua
