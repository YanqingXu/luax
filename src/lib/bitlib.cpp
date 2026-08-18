/**
 * @file bitlib.cpp
 * @brief 只接受 integer alternative 的 UB-free bit32 库
 */

#include "lib/bitlib.hpp"

#include "core/table.hpp"
#include "lib/lib_registry.hpp"
#include "lib/numeric_args.hpp"
#include "vm/numeric_semantics.hpp"

#include <bit>
#include <functional>
#include <limits>

namespace Lua {
namespace {

[[nodiscard]] u32 argumentBits(LuaState* state, i32 index, StrView name) {
    return static_cast<u32>(std::bit_cast<u64>(StandardNumeric::strictInteger(state, index, name)));
}

void push(LuaState* state, u32 value) {
    state->pushValue(Value(static_cast<LuaInteger>(value)));
}

template <typename Combine> i32 fold(LuaState* state, StrView name, u32 initial, Combine combine) {
    u32 result = initial;
    for (i32 index = 1; index <= state->getTop(); ++index) {
        result = combine(result, argumentBits(state, index, name));
    }
    push(state, result);
    return 1;
}

i32 band(LuaState* state) {
    return fold(state, "bit32.band", std::numeric_limits<u32>::max(), std::bit_and<u32>{});
}
i32 bor(LuaState* state) {
    return fold(state, "bit32.bor", 0, std::bit_or<u32>{});
}
i32 bxor(LuaState* state) {
    return fold(state, "bit32.bxor", 0, std::bit_xor<u32>{});
}
i32 bnot(LuaState* state) {
    push(state, ~argumentBits(state, 1, "bit32.bnot"));
    return 1;
}
i32 btest(LuaState* state) {
    u32 result = std::numeric_limits<u32>::max();
    for (i32 index = 1; index <= state->getTop(); ++index) {
        result &= argumentBits(state, index, "bit32.btest");
    }
    state->pushBoolean(result != 0);
    return 1;
}

[[nodiscard]] u32 shift(u32 value, LuaInteger count, bool left) noexcept {
    if (count >= 0) {
        const u64 amount = static_cast<u64>(count);
        return amount >= 32 ? 0 : (left ? value << amount : value >> amount);
    }
    const u64 amount = VM::numeric::magnitude(count);
    return amount >= 32 ? 0 : (left ? value >> amount : value << amount);
}

i32 lshift(LuaState* state) {
    push(state,
         shift(argumentBits(state, 1, "bit32.lshift"), StandardNumeric::strictInteger(state, 2, "bit32.lshift"), true));
    return 1;
}
i32 rshift(LuaState* state) {
    push(state, shift(argumentBits(state, 1, "bit32.rshift"), StandardNumeric::strictInteger(state, 2, "bit32.rshift"),
                      false));
    return 1;
}
i32 arshift(LuaState* state) {
    const u32 value = argumentBits(state, 1, "bit32.arshift");
    const LuaInteger count = StandardNumeric::strictInteger(state, 2, "bit32.arshift");
    if (count < 0) {
        push(state, shift(value, count, false));
        return 1;
    }
    const u64 amount = static_cast<u64>(count);
    if (amount >= 32) {
        push(state, (value & 0x80000000U) != 0 ? std::numeric_limits<u32>::max() : 0U);
        return 1;
    }
    u32 result = value >> amount;
    if ((value & 0x80000000U) != 0 && amount != 0) {
        result |= std::numeric_limits<u32>::max() << (32U - static_cast<unsigned>(amount));
    }
    push(state, result);
    return 1;
}
i32 lrotate(LuaState* state) {
    const int count =
        static_cast<int>(std::bit_cast<u64>(StandardNumeric::strictInteger(state, 2, "bit32.lrotate")) & 31U);
    push(state, std::rotl(argumentBits(state, 1, "bit32.lrotate"), count));
    return 1;
}
i32 rrotate(LuaState* state) {
    const int count =
        static_cast<int>(std::bit_cast<u64>(StandardNumeric::strictInteger(state, 2, "bit32.rrotate")) & 31U);
    push(state, std::rotr(argumentBits(state, 1, "bit32.rrotate"), count));
    return 1;
}

struct Field {
    unsigned first;
    unsigned width;
};

Field field(LuaState* state, i32 firstIndex, i32 widthIndex, StrView name) {
    const LuaInteger first = StandardNumeric::strictInteger(state, firstIndex, name);
    const LuaInteger width =
        state->getTop() >= widthIndex ? StandardNumeric::strictInteger(state, widthIndex, name) : 1;
    if (first < 0 || first > 31) {
        StandardNumeric::argumentError(state, firstIndex, name, "field must be in [0, 31]");
    }
    if (width <= 0 || width > 32 - first) {
        StandardNumeric::argumentError(state, widthIndex, name, "field width out of range");
    }
    return {static_cast<unsigned>(first), static_cast<unsigned>(width)};
}

[[nodiscard]] u32 mask(unsigned width) noexcept {
    return width == 32 ? std::numeric_limits<u32>::max() : (u32{1} << width) - 1U;
}

i32 extract(LuaState* state) {
    const u32 value = argumentBits(state, 1, "bit32.extract");
    const Field selected = field(state, 2, 3, "bit32.extract");
    push(state, (value >> selected.first) & mask(selected.width));
    return 1;
}
i32 replace(LuaState* state) {
    const u32 value = argumentBits(state, 1, "bit32.replace");
    const u32 replacement = argumentBits(state, 2, "bit32.replace");
    const Field selected = field(state, 3, 4, "bit32.replace");
    const u32 baseMask = mask(selected.width);
    const u32 shiftedMask = baseMask << selected.first;
    push(state, (value & ~shiftedMask) | ((replacement & baseMask) << selected.first));
    return 1;
}
i32 countlz(LuaState* state) {
    push(state, static_cast<u32>(std::countl_zero(argumentBits(state, 1, "bit32.countlz"))));
    return 1;
}
i32 countrz(LuaState* state) {
    push(state, static_cast<u32>(std::countr_zero(argumentBits(state, 1, "bit32.countrz"))));
    return 1;
}
i32 byteswap(LuaState* state) {
    push(state, std::byteswap(argumentBits(state, 1, "bit32.byteswap")));
    return 1;
}

} // namespace

void openBit32Lib(LuaState* state) {
    if (state == nullptr) {
        return;
    }
    state->requireStandardLibrary("bit32");
    Table* table = FunctionRegistrar::createLibTable(state, "bit32");
    FunctionRegistrar(state)
        .addGlobal("band", band)
        .addGlobal("bor", bor)
        .addGlobal("bxor", bxor)
        .addGlobal("bnot", bnot)
        .addGlobal("btest", btest)
        .addGlobal("lshift", lshift)
        .addGlobal("rshift", rshift)
        .addGlobal("arshift", arshift)
        .addGlobal("lrotate", lrotate)
        .addGlobal("rrotate", rrotate)
        .addGlobal("extract", extract)
        .addGlobal("replace", replace)
        .addGlobal("countlz", countlz)
        .addGlobal("countrz", countrz)
        .addGlobal("byteswap", byteswap)
        .commitToTable(table);
}

} // namespace Lua
