/** @file random_library.cpp @brief Explicit independent SplitMix64 v1 streams. */
#include "stdlib/random_library.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/userdata.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/runtime_random.hpp"
#include "stdlib/native_call.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <bit>
#include <utility>

namespace Lua {
namespace {

constexpr TypeTag RandomStreamTypeTag{0x4c58524eU, 1U}; // "LXRN", private stream state.

void requireCount(NativeCallFrame& frame, usize count, StrView name) {
    if (frame.arguments().size() != count) {
        throw RuntimeError("random." + Str(name) + ": incorrect argument count");
    }
}

LuaInteger integerArgument(NativeCallFrame& frame, usize index, StrView name) {
    const Value& value = frame.arguments().value(index);
    if (!value.isInteger())
        throw RuntimeError(badArgumentMessage(index, "random." + Str(name), "integer expected"));
    return value.asInteger();
}

RuntimeRandom& streamArgument(NativeCallFrame& frame, StrView name) {
    const Value& value = frame.arguments().value(0);
    if (!value.isUserdata() || value.asUserdata() == nullptr ||
        value.asUserdata()->getTypeTag() != RandomStreamTypeTag || value.asUserdata()->getCapability() != 0 ||
        value.asUserdata()->getDataSize() != sizeof(RuntimeRandom)) {
        throw RuntimeError(badArgumentMessage(0, "random." + Str(name), "random stream expected"));
    }
    return *value.asUserdata()->getTypedData<RuntimeRandom>();
}

void publishStream(NativeCallFrame& frame, u64 state) {
    frame.consumeNativeWork();
    auto result = frame.makeTemporaryUserdata(sizeof(RuntimeRandom), RandomStreamTypeTag);
    result.value().asUserdata()->constructData<RuntimeRandom>(state);
    frame.results().addValue(result.value());
}

void randomNew(NativeCallFrame& frame) {
    requireCount(frame, 1, "new");
    publishStream(frame, static_cast<u64>(integerArgument(frame, 0, "new")));
}

void randomClone(NativeCallFrame& frame) {
    requireCount(frame, 1, "clone");
    publishStream(frame, streamArgument(frame, "clone").state());
}

u64 next(NativeCallFrame& frame, RuntimeRandom& stream) {
    // Charge before advancing so even rejection-sampling retries remain interruptible.
    frame.consumeNativeWork();
    return stream.nextU64();
}

void randomNumber(NativeCallFrame& frame) {
    requireCount(frame, 1, "number");
    RuntimeRandom& stream = streamArgument(frame, "number");
    constexpr LuaNumber Scale = 1.0 / 9007199254740992.0;
    frame.results().addNumber(static_cast<LuaNumber>(next(frame, stream) >> 11U) * Scale);
}

void randomInteger(NativeCallFrame& frame) {
    requireCount(frame, 3, "integer");
    RuntimeRandom& stream = streamArgument(frame, "integer");
    const LuaInteger lower = integerArgument(frame, 1, "integer");
    const LuaInteger upper = integerArgument(frame, 2, "integer");
    if (lower > upper)
        throw RuntimeError("random.integer: interval is empty");
    const u64 bound = static_cast<u64>(upper) - static_cast<u64>(lower) + 1U;
    u64 offset;
    if (bound == 0) {
        offset = next(frame, stream);
    } else {
        const u64 threshold = (0ULL - bound) % bound;
        u64 bits;
        do {
            bits = next(frame, stream);
        } while (bits < threshold);
        offset = bits % bound;
    }
    frame.results().addInteger(std::bit_cast<LuaInteger>(static_cast<u64>(lower) + offset));
}

constexpr std::array<std::pair<StrView, NativeFunction>, 4> RandomFunctions{{
    {"new", randomNew},
    {"clone", randomClone},
    {"number", randomNumber},
    {"integer", randomInteger},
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

void installRandomLibrary(LuaState& state, Table& environment) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        environment.set(Value(global.getStringPool().intern("random")), Value(library));
        for (const auto& [name, callback] : RandomFunctions) {
            registerFunction(state, environment, *library, name, callback);
        }
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);
}

} // namespace Lua
