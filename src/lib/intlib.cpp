/**
 * @file intlib.cpp
 * @brief 不经过 binary64 的 Luax integer 标准库
 */

#include "lib/intlib.hpp"

#include "common/number_conversion.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "lib/lib_registry.hpp"
#include "lib/numeric_args.hpp"
#include "vm/numeric_semantics.hpp"
#include "vm/state/lua_state.hpp"

#include <bit>
#include <algorithm>
#include <functional>
#include <limits>

namespace Lua {
namespace {

static_assert(sizeof(LuaInteger) == sizeof(u64));

using StandardNumeric::strictInteger;

[[nodiscard]] u64 integerBits(LuaInteger value) noexcept {
    return std::bit_cast<u64>(value);
}

[[nodiscard]] LuaInteger fromBits(u64 value) noexcept {
    return std::bit_cast<LuaInteger>(value);
}

void requireArguments(LuaState* state, i32 count, StrView name) {
    if (state->getTop() < count) {
        state->error(("integer." + Str(name) + ": missing argument").c_str());
    }
}

void pushInteger(LuaState* state, LuaInteger value) {
    state->pushValue(Value(value));
}

i32 integerCreate(LuaState* state) {
    requireArguments(state, 1, "create");
    const Value& value = state->at(1);
    if (value.isInteger()) {
        state->pushValue(value);
        return 1;
    }
    if (value.isNumber()) {
        const auto converted = checkedLuaInteger64(value.asNumber(), IntegerConversion::Exact);
        if (converted) {
            pushInteger(state, *converted);
            return 1;
        }
    }
    state->pushNil();
    return 1;
}

i32 integerFromString(LuaState* state) {
    requireArguments(state, 1, "fromstring");
    if (!state->at(1).isString()) {
        StandardNumeric::argumentError(state, 1, "integer.fromstring", "string expected");
    }
    const i32 base = state->getTop() >= 2 ? StandardNumeric::integer32(state, 2, "integer.fromstring",
                                                                       StandardNumeric::IntegerMode::Exact)
                                          : 10;
    if (base < 2 || base > 36) {
        StandardNumeric::argumentError(state, 2, "integer.fromstring", "base out of range");
    }
    GCString* string = state->at(1).asString();
    state->consumeNativeWork(string->getLength());
    if (const Opt<LuaInteger> result = parseLuaInteger(string->view(), base)) {
        pushInteger(state, *result);
    } else {
        state->pushNil();
    }
    return 1;
}

i32 integerToNumber(LuaState* state) {
    requireArguments(state, 1, "tonumber");
    state->pushNumber(VM::numeric::exactNumber(strictInteger(state, 1, "integer.tonumber"), "integer.tonumber"));
    return 1;
}

i32 integerNeg(LuaState* state) {
    requireArguments(state, 1, "neg");
    pushInteger(state, VM::numeric::checkedNegate(strictInteger(state, 1, "integer.neg")));
    return 1;
}

i32 integerAdd(LuaState* state) {
    requireArguments(state, 2, "add");
    pushInteger(
        state, VM::numeric::checkedAdd(strictInteger(state, 1, "integer.add"), strictInteger(state, 2, "integer.add")));
    return 1;
}

i32 integerSub(LuaState* state) {
    requireArguments(state, 2, "sub");
    pushInteger(
        state, VM::numeric::checkedSub(strictInteger(state, 1, "integer.sub"), strictInteger(state, 2, "integer.sub")));
    return 1;
}

i32 integerMul(LuaState* state) {
    requireArguments(state, 2, "mul");
    pushInteger(
        state, VM::numeric::checkedMul(strictInteger(state, 1, "integer.mul"), strictInteger(state, 2, "integer.mul")));
    return 1;
}

i32 integerDiv(LuaState* state) {
    requireArguments(state, 2, "div");
    pushInteger(state, VM::numeric::truncateDivide(strictInteger(state, 1, "integer.div"),
                                                   strictInteger(state, 2, "integer.div")));
    return 1;
}

i32 integerFloorDiv(LuaState* state) {
    requireArguments(state, 2, "idiv");
    pushInteger(state, VM::numeric::floorDivide(strictInteger(state, 1, "integer.idiv"),
                                                strictInteger(state, 2, "integer.idiv")));
    return 1;
}

i32 integerRem(LuaState* state) {
    requireArguments(state, 2, "rem");
    pushInteger(state, VM::numeric::truncateModulo(strictInteger(state, 1, "integer.rem"),
                                                   strictInteger(state, 2, "integer.rem")));
    return 1;
}

i32 integerMod(LuaState* state) {
    requireArguments(state, 2, "mod");
    pushInteger(state, VM::numeric::floorModulo(strictInteger(state, 1, "integer.mod"),
                                                strictInteger(state, 2, "integer.mod")));
    return 1;
}

i32 integerUnsignedDiv(LuaState* state) {
    requireArguments(state, 2, "udiv");
    const u64 left = integerBits(strictInteger(state, 1, "integer.udiv"));
    const u64 right = integerBits(strictInteger(state, 2, "integer.udiv"));
    if (right == 0) {
        VM::numeric::divisionByZero("integer unsigned division");
    }
    pushInteger(state, fromBits(left / right));
    return 1;
}

i32 integerUnsignedRem(LuaState* state) {
    requireArguments(state, 2, "urem");
    const u64 left = integerBits(strictInteger(state, 1, "integer.urem"));
    const u64 right = integerBits(strictInteger(state, 2, "integer.urem"));
    if (right == 0) {
        VM::numeric::divisionByZero("integer unsigned remainder");
    }
    pushInteger(state, fromBits(left % right));
    return 1;
}

template <typename Compare>
i32 integerCompare(LuaState* state, StrView name, Compare compare, bool unsignedValues = false) {
    requireArguments(state, 2, name);
    const LuaInteger left = strictInteger(state, 1, "integer comparison");
    const LuaInteger right = strictInteger(state, 2, "integer comparison");
    state->pushBoolean(unsignedValues ? compare(integerBits(left), integerBits(right)) : compare(left, right));
    return 1;
}

i32 integerMin(LuaState* state) {
    requireArguments(state, 1, "min");
    LuaInteger result = strictInteger(state, 1, "integer.min");
    for (i32 index = 2; index <= state->getTop(); ++index) {
        result = std::min(result, strictInteger(state, index, "integer.min"));
    }
    pushInteger(state, result);
    return 1;
}

i32 integerMax(LuaState* state) {
    requireArguments(state, 1, "max");
    LuaInteger result = strictInteger(state, 1, "integer.max");
    for (i32 index = 2; index <= state->getTop(); ++index) {
        result = std::max(result, strictInteger(state, index, "integer.max"));
    }
    pushInteger(state, result);
    return 1;
}

i32 integerClamp(LuaState* state) {
    requireArguments(state, 3, "clamp");
    const LuaInteger value = strictInteger(state, 1, "integer.clamp");
    const LuaInteger minimum = strictInteger(state, 2, "integer.clamp");
    const LuaInteger maximum = strictInteger(state, 3, "integer.clamp");
    if (minimum > maximum) {
        StandardNumeric::argumentError(state, 3, "integer.clamp", "max must be greater than or equal to min");
    }
    pushInteger(state, std::clamp(value, minimum, maximum));
    return 1;
}

template <typename Combine> i32 integerFold(LuaState* state, StrView name, u64 initial, Combine combine) {
    u64 result = initial;
    for (i32 index = 1; index <= state->getTop(); ++index) {
        result = combine(result, integerBits(strictInteger(state, index, name)));
    }
    pushInteger(state, fromBits(result));
    return 1;
}

i32 integerBand(LuaState* state) {
    return integerFold(state, "integer.band", std::numeric_limits<u64>::max(), std::bit_and<u64>{});
}
i32 integerBor(LuaState* state) {
    return integerFold(state, "integer.bor", 0, std::bit_or<u64>{});
}
i32 integerBxor(LuaState* state) {
    return integerFold(state, "integer.bxor", 0, std::bit_xor<u64>{});
}
i32 integerBnot(LuaState* state) {
    requireArguments(state, 1, "bnot");
    pushInteger(state, fromBits(~integerBits(strictInteger(state, 1, "integer.bnot"))));
    return 1;
}
i32 integerBtest(LuaState* state) {
    u64 result = std::numeric_limits<u64>::max();
    for (i32 index = 1; index <= state->getTop(); ++index) {
        result &= integerBits(strictInteger(state, index, "integer.btest"));
    }
    state->pushBoolean(result != 0);
    return 1;
}

[[nodiscard]] u64 logicalShift(u64 value, LuaInteger shift, bool left) noexcept {
    if (shift >= 0) {
        const u64 count = static_cast<u64>(shift);
        return count >= 64 ? 0 : (left ? value << count : value >> count);
    }
    const u64 count = VM::numeric::magnitude(shift);
    return count >= 64 ? 0 : (left ? value >> count : value << count);
}

i32 integerLshift(LuaState* state) {
    requireArguments(state, 2, "lshift");
    pushInteger(state, fromBits(logicalShift(integerBits(strictInteger(state, 1, "integer.lshift")),
                                             strictInteger(state, 2, "integer.lshift"), true)));
    return 1;
}
i32 integerRshift(LuaState* state) {
    requireArguments(state, 2, "rshift");
    pushInteger(state, fromBits(logicalShift(integerBits(strictInteger(state, 1, "integer.rshift")),
                                             strictInteger(state, 2, "integer.rshift"), false)));
    return 1;
}
i32 integerArshift(LuaState* state) {
    requireArguments(state, 2, "arshift");
    const LuaInteger value = strictInteger(state, 1, "integer.arshift");
    const LuaInteger shift = strictInteger(state, 2, "integer.arshift");
    if (shift < 0) {
        pushInteger(state, fromBits(logicalShift(integerBits(value), shift, false)));
        return 1;
    }
    const u64 count = static_cast<u64>(shift);
    if (count >= 64) {
        pushInteger(state, value < 0 ? LuaInteger{-1} : LuaInteger{0});
        return 1;
    }
    u64 result = integerBits(value) >> count;
    if (value < 0 && count != 0) {
        result |= std::numeric_limits<u64>::max() << (64U - static_cast<unsigned>(count));
    }
    pushInteger(state, fromBits(result));
    return 1;
}

i32 integerLrotate(LuaState* state) {
    requireArguments(state, 2, "lrotate");
    const u64 value = integerBits(strictInteger(state, 1, "integer.lrotate"));
    const int count = static_cast<int>(integerBits(strictInteger(state, 2, "integer.lrotate")) & 63U);
    pushInteger(state, fromBits(std::rotl(value, count)));
    return 1;
}
i32 integerRrotate(LuaState* state) {
    requireArguments(state, 2, "rrotate");
    const u64 value = integerBits(strictInteger(state, 1, "integer.rrotate"));
    const int count = static_cast<int>(integerBits(strictInteger(state, 2, "integer.rrotate")) & 63U);
    pushInteger(state, fromBits(std::rotr(value, count)));
    return 1;
}

struct BitField {
    unsigned first;
    unsigned width;
};

BitField bitField(LuaState* state, i32 firstIndex, i32 widthIndex, StrView functionName) {
    const LuaInteger first = strictInteger(state, firstIndex, functionName);
    const LuaInteger width = state->getTop() >= widthIndex ? strictInteger(state, widthIndex, functionName) : 1;
    if (first < 0 || first > 63) {
        StandardNumeric::argumentError(state, firstIndex, functionName, "field must be in [0, 63]");
    }
    if (width <= 0 || width > 64 - first) {
        StandardNumeric::argumentError(state, widthIndex, functionName, "field width out of range");
    }
    return {static_cast<unsigned>(first), static_cast<unsigned>(width)};
}

[[nodiscard]] u64 lowMask(unsigned width) noexcept {
    return width == 64 ? std::numeric_limits<u64>::max() : (u64{1} << width) - 1U;
}

i32 integerExtract(LuaState* state) {
    requireArguments(state, 2, "extract");
    const u64 value = integerBits(strictInteger(state, 1, "integer.extract"));
    const BitField field = bitField(state, 2, 3, "integer.extract");
    pushInteger(state, fromBits((value >> field.first) & lowMask(field.width)));
    return 1;
}
i32 integerReplace(LuaState* state) {
    requireArguments(state, 3, "replace");
    const u64 value = integerBits(strictInteger(state, 1, "integer.replace"));
    const u64 replacement = integerBits(strictInteger(state, 2, "integer.replace"));
    const BitField field = bitField(state, 3, 4, "integer.replace");
    const u64 mask = lowMask(field.width);
    const u64 shiftedMask = mask << field.first;
    pushInteger(state, fromBits((value & ~shiftedMask) | ((replacement & mask) << field.first)));
    return 1;
}

i32 integerCountLeadingZeros(LuaState* state) {
    requireArguments(state, 1, "countlz");
    pushInteger(state,
                static_cast<LuaInteger>(std::countl_zero(integerBits(strictInteger(state, 1, "integer.countlz")))));
    return 1;
}
i32 integerCountTrailingZeros(LuaState* state) {
    requireArguments(state, 1, "countrz");
    pushInteger(state,
                static_cast<LuaInteger>(std::countr_zero(integerBits(strictInteger(state, 1, "integer.countrz")))));
    return 1;
}
i32 integerByteSwap(LuaState* state) {
    requireArguments(state, 1, "byteswap");
    pushInteger(state, fromBits(std::byteswap(integerBits(strictInteger(state, 1, "integer.byteswap")))));
    return 1;
}

} // namespace

void openIntegerLib(LuaState* state) {
    if (state == nullptr) {
        return;
    }
    state->requireStandardLibrary("integer");
    Table* table = FunctionRegistrar::createLibTable(state, "integer");
    FunctionRegistrar(state)
        .addGlobal("create", integerCreate)
        .addGlobal("fromstring", integerFromString)
        .addGlobal("tonumber", integerToNumber)
        .addGlobal("neg", integerNeg)
        .addGlobal("add", integerAdd)
        .addGlobal("sub", integerSub)
        .addGlobal("mul", integerMul)
        .addGlobal("div", integerDiv)
        .addGlobal("idiv", integerFloorDiv)
        .addGlobal("rem", integerRem)
        .addGlobal("mod", integerMod)
        .addGlobal("udiv", integerUnsignedDiv)
        .addGlobal("urem", integerUnsignedRem)
        .addGlobal("min", integerMin)
        .addGlobal("max", integerMax)
        .addGlobal("clamp", integerClamp)
        .addGlobal("band", integerBand)
        .addGlobal("bor", integerBor)
        .addGlobal("bxor", integerBxor)
        .addGlobal("bnot", integerBnot)
        .addGlobal("btest", integerBtest)
        .addGlobal("lt", [](LuaState* L) { return integerCompare(L, "lt", std::less<>{}); })
        .addGlobal("le", [](LuaState* L) { return integerCompare(L, "le", std::less_equal<>{}); })
        .addGlobal("gt", [](LuaState* L) { return integerCompare(L, "gt", std::greater<>{}); })
        .addGlobal("ge", [](LuaState* L) { return integerCompare(L, "ge", std::greater_equal<>{}); })
        .addGlobal("ult", [](LuaState* L) { return integerCompare(L, "ult", std::less<>{}, true); })
        .addGlobal("ule", [](LuaState* L) { return integerCompare(L, "ule", std::less_equal<>{}, true); })
        .addGlobal("ugt", [](LuaState* L) { return integerCompare(L, "ugt", std::greater<>{}, true); })
        .addGlobal("uge", [](LuaState* L) { return integerCompare(L, "uge", std::greater_equal<>{}, true); })
        .addGlobal("lshift", integerLshift)
        .addGlobal("rshift", integerRshift)
        .addGlobal("arshift", integerArshift)
        .addGlobal("lrotate", integerLrotate)
        .addGlobal("rrotate", integerRrotate)
        .addGlobal("extract", integerExtract)
        .addGlobal("replace", integerReplace)
        .addGlobal("countlz", integerCountLeadingZeros)
        .addGlobal("countrz", integerCountTrailingZeros)
        .addGlobal("byteswap", integerByteSwap)
        .commitToTable(table);

    auto& pool = state->getGlobalState().getStringPool();
    table->set(Value(pool.intern("maxsigned")), Value(std::numeric_limits<LuaInteger>::max()));
    table->set(Value(pool.intern("minsigned")), Value(std::numeric_limits<LuaInteger>::min()));
}

} // namespace Lua
