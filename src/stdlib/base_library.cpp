/**
 * @file base_library.cpp
 * @brief Deterministic strict-profile base-library functions.
 */

#include "stdlib/base_library.hpp"

#include "common/lua_error.hpp"
#include "common/number_conversion.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_call.hpp"
#include "stdlib/native_function.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

namespace Lua {
namespace {

[[noreturn]] void argumentError(usize index, StrView functionName, StrView detail) {
    throw RuntimeError(std::format("bad argument #{} to '{}' ({})", index + 1, functionName, detail));
}

void requireArguments(const NativeArgumentReader& arguments, usize count, StrView name) {
    if (arguments.size() < count) {
        throw RuntimeError(Str(name) + ": missing argument");
    }
}

[[nodiscard]] LuaInteger exactInteger(const NativeArgumentReader& arguments, usize index, StrView functionName) {
    const Value& value = arguments.value(index);
    if (const Opt<LuaInteger> converted = value.tryGetExactInteger()) {
        return *converted;
    }
    argumentError(index, functionName, "integer expected");
}

[[nodiscard]] i32 baseArgument(const NativeArgumentReader& arguments, usize index, StrView functionName) {
    const LuaInteger value = exactInteger(arguments, index, functionName);
    if (value < 2 || value > 36) {
        argumentError(index, functionName, "base out of range");
    }
    return static_cast<i32>(value);
}

[[nodiscard]] Table& tableArgument(const NativeArgumentReader& arguments, usize index, StrView functionName) {
    const Value& value = arguments.value(index);
    if (!value.isTable()) {
        argumentError(index, functionName, "table expected");
    }
    return *value.asTable();
}

[[nodiscard]] StrView strictTypeName(const Value& value) noexcept {
    switch (value.getType()) {
    case ValueType::Nil:
        return "nil";
    case ValueType::Boolean:
        return "boolean";
    case ValueType::LightUserdata:
        return "lightuserdata";
    case ValueType::Number:
        return "number";
    case ValueType::String:
        return "string";
    case ValueType::Table:
        return "table";
    case ValueType::Function:
        return "function";
    case ValueType::Userdata:
        return "userdata";
    case ValueType::Thread:
        return "thread";
    case ValueType::Integer:
        return "integer";
    case ValueType::TaggedScalar:
        return "tagged_scalar";
    }
    return "unknown";
}

[[nodiscard]] Str deterministicString(const Value& value) {
    if (value.isInteger()) {
        std::array<char, 32> buffer{};
        const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value.asInteger());
        if (converted.ec != std::errc{}) {
            throw RuntimeError("tostring: failed to format integer");
        }
        return Str(buffer.data(), converted.ptr);
    }
    if (value.isNumber()) {
        return luaNumberToString(value.asNumber());
    }
    if (value.isTaggedScalar()) {
        return value.toString();
    }
    if (value.isBoolean()) {
        return value.asBoolean() ? "true" : "false";
    }
    if (value.isNil()) {
        return "nil";
    }
    return Str(strictTypeName(value));
}

[[noreturn]] void rethrowProtectedError(const NativeProtectedCallResult& call, StrView context) {
    if (call.values().empty()) {
        throw RuntimeError(Str(context) + ": protected call failed without an error object");
    }
    throw RuntimeError(call.values().front());
}

void publishProtectedResults(NativeCallFrame& frame, const NativeProtectedCallResult& call, StrView name) {
    if (call.values().size() >= frame.resultLimit()) {
        throw RuntimeError(Str(name) + ": too many results");
    }
    frame.consumeNativeWork(call.values().size() + 1);
    frame.results().addBoolean(call.succeeded());
    for (const Value& value : call.values()) {
        frame.results().addValue(value);
    }
}

void baseType(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "type");
    frame.results().addString(strictTypeName(arguments.value(0)));
}

void baseToString(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "tostring");
    const Value& original = arguments.value(0);

    const Value metatable = frame.metatable(original);
    if (metatable.isTable()) {
        const Value method = metatable.asTable()->get(frame.internString("__tostring"));
        if (!method.isNil()) {
            const std::array<Value, 1> nestedArguments{original};
            const NativeProtectedCallResult call =
                frame.protectedCall(method, nestedArguments, nullptr, static_cast<usize>(1));
            if (!call.succeeded()) {
                rethrowProtectedError(call, "tostring");
            }
            if (call.values().size() != 1 || !call.values().front().isString()) {
                throw RuntimeError("tostring: __tostring must return a string");
            }
            frame.results().addValue(call.values().front());
            return;
        }
    }

    if (original.isString()) {
        frame.results().addValue(original);
        return;
    }
    frame.results().addString(deterministicString(original));
}

void baseError(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const Value error = arguments.size() >= 1 ? arguments.value(0) : Value();
    const LuaInteger level =
        arguments.size() >= 2 && !arguments.value(1).isNil() ? exactInteger(arguments, 1, "error") : LuaInteger{1};
    frame.raiseError(error, level);
}

void baseProtectedCall(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "pcall");
    const std::span<const Value> nestedArguments = arguments.values().subspan(1);
    const NativeProtectedCallResult call = frame.protectedCall(arguments.value(0), nestedArguments);
    publishProtectedResults(frame, call, "pcall");
}

void baseExtendedProtectedCall(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "xpcall");
    const NativeProtectedCallResult call = frame.protectedCall(arguments.value(0), {}, &arguments.value(1));
    publishProtectedResults(frame, call, "xpcall");
}

void baseToNumber(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "tonumber");

    const bool hasBase = arguments.size() >= 2 && !arguments.value(1).isNil();
    const i32 base = hasBase ? baseArgument(arguments, 1, "tonumber") : 0;
    const Value& input = arguments.value(0);
    if (!hasBase && input.isNumeric()) {
        frame.results().addValue(input);
        return;
    }
    if (!input.isString()) {
        frame.results().addNil();
        return;
    }

    const StrView text = input.asString()->view();
    frame.consumeNativeWork(text.size());
    if (const Opt<LuaInteger> integer = parseLuaInteger(text, base)) {
        frame.results().addInteger(*integer);
        return;
    }
    if (!hasBase) {
        LuaNumber number = 0.0;
        if (luaStringToNumber(text, number)) {
            frame.results().addNumber(number);
            return;
        }
    }
    frame.results().addNil();
}

void baseAssert(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "assert");
    if (!arguments.value(0).isTrue()) {
        if (arguments.size() >= 2) {
            throw RuntimeError(arguments.value(1));
        }
        throw RuntimeError("assertion failed!");
    }
    if (arguments.size() > frame.resultLimit()) {
        throw RuntimeError("assert: too many results");
    }
    frame.consumeNativeWork(arguments.size());
    for (usize index = 0; index < arguments.size(); ++index) {
        frame.results().addValue(arguments.value(index));
    }
}

void baseSetMetatable(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "setmetatable");
    Table& table = tableArgument(arguments, 0, "setmetatable");
    const Value& requested = arguments.value(1);
    if (!requested.isNil() && !requested.isTable()) {
        argumentError(1, "setmetatable", "nil or table expected");
    }

    if (Table* current = table.getMetatable()) {
        const Value protection = current->get(frame.internString("__metatable"));
        if (!protection.isNil()) {
            throw RuntimeError("cannot change a protected metatable");
        }
    }
    table.setMetatable(requested.isTable() ? requested.asTable() : nullptr);
    frame.results().addValue(arguments.value(0));
}

void baseGetMetatable(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "getmetatable");
    const Value metatable = frame.metatable(arguments.value(0));
    if (!metatable.isTable()) {
        frame.results().addNil();
        return;
    }
    const Value protection = metatable.asTable()->get(frame.internString("__metatable"));
    frame.results().addValue(protection.isNil() ? metatable : protection);
}

void baseNext(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "next");
    Table& table = tableArgument(arguments, 0, "next");
    const Value key = arguments.size() >= 2 ? arguments.value(1) : Value();
    Value nextKey;
    Value nextValue;
    frame.consumeNativeWork();
    if (table.next(key, nextKey, nextValue)) {
        frame.results().addValue(nextKey);
        frame.results().addValue(nextValue);
    }
}

void basePairs(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "pairs");
    (void)tableArgument(arguments, 0, "pairs");
    frame.results().addNativeFunction(baseNext);
    frame.results().addValue(arguments.value(0));
    frame.results().addNil();
}

void baseIpairsIterator(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "ipairs iterator");
    Table& table = tableArgument(arguments, 0, "ipairs iterator");
    const LuaInteger current = exactInteger(arguments, 1, "ipairs iterator");
    if (current == std::numeric_limits<LuaInteger>::max()) {
        return;
    }
    const LuaInteger next = current + 1;
    const Value value = table.get(Value(next));
    frame.consumeNativeWork();
    if (!value.isNil()) {
        frame.results().addInteger(next);
        frame.results().addValue(value);
    }
}

void baseIpairs(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "ipairs");
    (void)tableArgument(arguments, 0, "ipairs");
    frame.results().addNativeFunction(baseIpairsIterator);
    frame.results().addValue(arguments.value(0));
    frame.results().addInteger(0);
}

void baseRawGet(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "rawget");
    Table& table = tableArgument(arguments, 0, "rawget");
    frame.results().addValue(table.get(arguments.value(1)));
}

void baseRawSet(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 3, "rawset");
    Table& table = tableArgument(arguments, 0, "rawset");
    const Value& key = arguments.value(1);
    if (key.isNil()) {
        argumentError(1, "rawset", "table index is nil");
    }
    if (key.isNumber() && std::isnan(key.asNumber())) {
        argumentError(1, "rawset", "table index is NaN");
    }
    table.set(key, arguments.value(2));
    frame.results().addValue(arguments.value(0));
}

void baseRawEqual(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "rawequal");
    const Value& left = arguments.value(0);
    const Value& right = arguments.value(1);
    if (left.isTaggedScalar() && right.isTaggedScalar() && left.asTaggedScalar().type != right.asTaggedScalar().type) {
        throw RuntimeError("rawequal: cannot compare TaggedScalar values with different type tags");
    }
    frame.results().addBoolean(left == right);
}

void baseSelect(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "select");
    const Value& selector = arguments.value(0);
    if (selector.isString() && selector.asString()->view() == "#") {
        frame.results().addInteger(static_cast<LuaInteger>(arguments.size() - 1));
        return;
    }

    LuaInteger index = exactInteger(arguments, 0, "select");
    const LuaInteger argumentCount = static_cast<LuaInteger>(arguments.size());
    if (index < 0) {
        index = argumentCount + index;
    } else if (index > argumentCount) {
        index = argumentCount;
    }
    if (index < 1) {
        argumentError(0, "select", "index out of range");
    }

    const usize first = static_cast<usize>(index);
    const usize count = arguments.size() - first;
    if (count > frame.resultLimit()) {
        throw RuntimeError("select: too many results");
    }
    frame.consumeNativeWork(count == 0 ? 1 : count);
    for (usize position = first; position < arguments.size(); ++position) {
        frame.results().addValue(arguments.value(position));
    }
}

void baseUnpack(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 1, "unpack");
    Table& table = tableArgument(arguments, 0, "unpack");
    const usize tableLength = table.length();
    if (tableLength > static_cast<usize>(std::numeric_limits<LuaInteger>::max())) {
        throw RuntimeError("unpack: table length is out of range");
    }
    const LuaInteger first =
        arguments.size() >= 2 && !arguments.value(1).isNil() ? exactInteger(arguments, 1, "unpack") : LuaInteger{1};
    const LuaInteger last = arguments.size() >= 3 && !arguments.value(2).isNil() ? exactInteger(arguments, 2, "unpack")
                                                                                 : static_cast<LuaInteger>(tableLength);
    if (first > last) {
        return;
    }

    const u64 distance = static_cast<u64>(last) - static_cast<u64>(first);
    if (distance >= static_cast<u64>(frame.resultLimit())) {
        throw RuntimeError("unpack: too many results");
    }
    const usize count = static_cast<usize>(distance + 1U);
    frame.consumeNativeWork(count);
    for (usize offset = 0; offset < count; ++offset) {
        frame.results().addValue(table.get(Value(first + static_cast<LuaInteger>(offset))));
    }
}

constexpr std::array<std::pair<StrView, NativeFunction>, 17> BaseFunctions{{
    {"type", baseType},
    {"tostring", baseToString},
    {"tonumber", baseToNumber},
    {"error", baseError},
    {"assert", baseAssert},
    {"setmetatable", baseSetMetatable},
    {"getmetatable", baseGetMetatable},
    {"next", baseNext},
    {"pairs", basePairs},
    {"ipairs", baseIpairs},
    {"rawget", baseRawGet},
    {"rawset", baseRawSet},
    {"rawequal", baseRawEqual},
    {"select", baseSelect},
    {"unpack", baseUnpack},
    {"pcall", baseProtectedCall},
    {"xpcall", baseExtendedProtectedCall},
}};

void registerFunction(LuaState& state, Table& environment, StrView name, NativeFunction callback) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Function* function = gc.createRoot<Function>(callback);
    try {
        function->setEnv(&environment);
        environment.set(Value(global.getStringPool().intern(name)), Value(function));
    } catch (...) {
        gc.removeRoot(function);
        throw;
    }
    gc.removeRoot(function);
}

} // namespace

void installBaseLibrary(LuaState& state, Table& environment) {
    GlobalState& global = state.getGlobalState();
    environment.set(Value(global.getStringPool().intern("_G")), Value(&environment));
    environment.set(Value(global.getStringPool().intern("_VERSION")),
                    Value(global.getStringPool().intern("Luax 0.1 (YanGameStrictV1)")));
    for (const auto& [name, callback] : BaseFunctions) {
        registerFunction(state, environment, name, callback);
    }
}

} // namespace Lua
