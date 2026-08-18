/**
 * @file bit32_library.cpp
 * @brief Complete product bit32 library implemented on typed native call frames.
 */

#include "stdlib/bit32_library.hpp"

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
#include <format>
#include <functional>
#include <limits>
#include <utility>

namespace Lua {
namespace {

[[noreturn]] void argumentError(usize index, StrView functionName, StrView detail) {
    throw RuntimeError(std::format("bad argument #{} to '{}' ({})", index + 1, functionName, detail));
}

void requireArguments(const NativeArgumentReader& arguments, usize count, StrView name) {
    if (arguments.size() < count) {
        throw RuntimeError("bit32." + Str(name) + ": missing argument");
    }
}

[[nodiscard]] LuaInteger strictInteger(const NativeArgumentReader& arguments, usize index, StrView functionName) {
    const Value& value = arguments.value(index);
    if (!value.isInteger()) {
        argumentError(index, functionName, "integer value expected");
    }
    return value.asInteger();
}

[[nodiscard]] u32 argumentBits(const NativeArgumentReader& arguments, usize index, StrView functionName) {
    return static_cast<u32>(std::bit_cast<u64>(strictInteger(arguments, index, functionName)));
}

void addBits(NativeCallFrame& frame, u32 value) {
    frame.results().addInteger(static_cast<LuaInteger>(value));
}

template <typename Combine> void bit32Fold(NativeCallFrame& frame, StrView name, u32 initial, Combine combine) {
    const NativeArgumentReader& arguments = frame.arguments();
    u32 result = initial;
    for (usize index = 0; index < arguments.size(); ++index) {
        result = combine(result, argumentBits(arguments, index, name));
    }
    addBits(frame, result);
}

void bit32Band(NativeCallFrame& frame) {
    bit32Fold(frame, "bit32.band", std::numeric_limits<u32>::max(), std::bit_and<u32>{});
}
void bit32Bor(NativeCallFrame& frame) {
    bit32Fold(frame, "bit32.bor", 0, std::bit_or<u32>{});
}
void bit32Bxor(NativeCallFrame& frame) {
    bit32Fold(frame, "bit32.bxor", 0, std::bit_xor<u32>{});
}
void bit32Bnot(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "bnot");
    addBits(frame, ~argumentBits(arguments, 0, "bit32.bnot"));
}
void bit32Btest(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    u32 result = std::numeric_limits<u32>::max();
    for (usize index = 0; index < arguments.size(); ++index) {
        result &= argumentBits(arguments, index, "bit32.btest");
    }
    frame.results().addBoolean(result != 0);
}

[[nodiscard]] u32 logicalShift(u32 value, LuaInteger shift, bool left) noexcept {
    if (shift >= 0) {
        const u64 count = static_cast<u64>(shift);
        return count >= 32 ? 0 : (left ? value << count : value >> count);
    }
    const u64 count = VM::numeric::magnitude(shift);
    return count >= 32 ? 0 : (left ? value >> count : value << count);
}

void bit32Lshift(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "lshift");
    addBits(frame, logicalShift(argumentBits(arguments, 0, "bit32.lshift"), strictInteger(arguments, 1, "bit32.lshift"),
                                true));
}
void bit32Rshift(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "rshift");
    addBits(frame, logicalShift(argumentBits(arguments, 0, "bit32.rshift"), strictInteger(arguments, 1, "bit32.rshift"),
                                false));
}
void bit32Arshift(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "arshift");
    const u32 value = argumentBits(arguments, 0, "bit32.arshift");
    const LuaInteger shift = strictInteger(arguments, 1, "bit32.arshift");
    if (shift < 0) {
        addBits(frame, logicalShift(value, shift, false));
        return;
    }

    const u64 count = static_cast<u64>(shift);
    if (count >= 32) {
        addBits(frame, (value & 0x80000000U) != 0 ? std::numeric_limits<u32>::max() : 0U);
        return;
    }
    u32 result = value >> count;
    if ((value & 0x80000000U) != 0 && count != 0) {
        result |= std::numeric_limits<u32>::max() << (32U - static_cast<unsigned>(count));
    }
    addBits(frame, result);
}
void bit32Lrotate(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "lrotate");
    const int count = static_cast<int>(std::bit_cast<u64>(strictInteger(arguments, 1, "bit32.lrotate")) & 31U);
    addBits(frame, std::rotl(argumentBits(arguments, 0, "bit32.lrotate"), count));
}
void bit32Rrotate(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "rrotate");
    const int count = static_cast<int>(std::bit_cast<u64>(strictInteger(arguments, 1, "bit32.rrotate")) & 31U);
    addBits(frame, std::rotr(argumentBits(arguments, 0, "bit32.rrotate"), count));
}

struct BitField {
    unsigned first;
    unsigned width;
};

BitField bitField(const NativeArgumentReader& arguments, usize firstIndex, usize widthIndex, StrView functionName) {
    const LuaInteger first = strictInteger(arguments, firstIndex, functionName);
    const LuaInteger width = arguments.size() > widthIndex ? strictInteger(arguments, widthIndex, functionName) : 1;
    if (first < 0 || first > 31) {
        argumentError(firstIndex, functionName, "field must be in [0, 31]");
    }
    if (width <= 0 || width > 32 - first) {
        argumentError(widthIndex, functionName, "field width out of range");
    }
    return {static_cast<unsigned>(first), static_cast<unsigned>(width)};
}

[[nodiscard]] u32 lowMask(unsigned width) noexcept {
    return width == 32 ? std::numeric_limits<u32>::max() : (u32{1} << width) - 1U;
}

void bit32Extract(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "extract");
    const u32 value = argumentBits(arguments, 0, "bit32.extract");
    const BitField field = bitField(arguments, 1, 2, "bit32.extract");
    addBits(frame, (value >> field.first) & lowMask(field.width));
}
void bit32Replace(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 3, "replace");
    const u32 value = argumentBits(arguments, 0, "bit32.replace");
    const u32 replacement = argumentBits(arguments, 1, "bit32.replace");
    const BitField field = bitField(arguments, 2, 3, "bit32.replace");
    const u32 mask = lowMask(field.width);
    const u32 shiftedMask = mask << field.first;
    addBits(frame, (value & ~shiftedMask) | ((replacement & mask) << field.first));
}
void bit32CountLeadingZeros(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "countlz");
    addBits(frame, static_cast<u32>(std::countl_zero(argumentBits(arguments, 0, "bit32.countlz"))));
}
void bit32CountTrailingZeros(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "countrz");
    addBits(frame, static_cast<u32>(std::countr_zero(argumentBits(arguments, 0, "bit32.countrz"))));
}
void bit32ByteSwap(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "byteswap");
    addBits(frame, std::byteswap(argumentBits(arguments, 0, "bit32.byteswap")));
}

constexpr std::array<std::pair<StrView, NativeFunction>, 15> Bit32Functions{{
    {"band", bit32Band},
    {"bor", bit32Bor},
    {"bxor", bit32Bxor},
    {"bnot", bit32Bnot},
    {"btest", bit32Btest},
    {"lshift", bit32Lshift},
    {"rshift", bit32Rshift},
    {"arshift", bit32Arshift},
    {"lrotate", bit32Lrotate},
    {"rrotate", bit32Rrotate},
    {"extract", bit32Extract},
    {"replace", bit32Replace},
    {"countlz", bit32CountLeadingZeros},
    {"countrz", bit32CountTrailingZeros},
    {"byteswap", bit32ByteSwap},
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

void installBit32Library(LuaState& state, Table& environment) {
    auto& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        environment.set(Value(global.getStringPool().intern("bit32")), Value(library));
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);

    for (const auto& [name, callback] : Bit32Functions) {
        registerFunction(state, environment, *library, name, callback);
    }
}

} // namespace Lua
