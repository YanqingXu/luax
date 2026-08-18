/**
 * @file table_library.cpp
 * @brief Strict-profile table library built on typed native frames.
 */

#include "stdlib/table_library.hpp"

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

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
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
        throw RuntimeError("table." + Str(name) + ": missing argument");
    }
}

[[nodiscard]] Table& tableArgument(const NativeArgumentReader& arguments, usize index, StrView name) {
    requireArguments(arguments, index + 1, name);
    const Value& value = arguments.value(index);
    if (!value.isTable() || value.asTable() == nullptr) {
        argumentError(index, "table." + Str(name), "table expected");
    }
    return *value.asTable();
}

[[nodiscard]] const Value& functionArgument(const NativeArgumentReader& arguments, usize index, StrView name) {
    requireArguments(arguments, index + 1, name);
    const Value& value = arguments.value(index);
    if (!value.isFunction() || value.asFunction() == nullptr) {
        argumentError(index, "table." + Str(name), "function expected");
    }
    return value;
}

[[nodiscard]] LuaInteger integerArgument(const NativeArgumentReader& arguments, usize index, StrView name) {
    requireArguments(arguments, index + 1, name);
    if (const Opt<LuaInteger> value = arguments.value(index).tryGetExactInteger()) {
        return *value;
    }
    argumentError(index, "table." + Str(name), "integer expected");
}

[[nodiscard]] LuaInteger tableLength(const Table& table, StrView name) {
    const usize length = table.length();
    if (length > static_cast<usize>(std::numeric_limits<LuaInteger>::max())) {
        throw RuntimeError("table." + Str(name) + ": table length is out of integer range");
    }
    return static_cast<LuaInteger>(length);
}

[[nodiscard]] Value arrayKey(LuaInteger index) {
    return Value(index);
}

[[nodiscard]] bool truthy(const Value& value) noexcept {
    return !value.isNil() && (!value.isBoolean() || value.asBoolean());
}

[[nodiscard]] Opt<Str> numericText(const Value& value, StrView name) {
    if (value.isString() && value.asString() != nullptr) {
        return Str(value.asString()->view());
    }
    if (value.isInteger()) {
        std::array<char, 32> buffer{};
        const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value.asInteger());
        if (converted.ec != std::errc{}) {
            throw RuntimeError("table." + Str(name) + ": integer formatting failed");
        }
        return Str(buffer.data(), converted.ptr);
    }
    if (value.isNumber()) {
        return luaNumberToString(value.asNumber());
    }
    return std::nullopt;
}

class TableOutput final {
public:
    explicit TableOutput(NativeCallFrame& frame) : frame_(&frame), bytes_(frame.makeByteBuffer()) {}

    void append(StrView text) {
        const usize limit = frame_->stringOutputLimit();
        if (text.size() > limit || bytes_.size() > limit - text.size()) {
            throw RuntimeError("table.concat: result exceeds resource limit");
        }
        frame_->consumeNativeWork(text.empty() ? 1 : text.size());
        bytes_.insert(bytes_.end(), text.begin(), text.end());
    }

    [[nodiscard]] StrView view() const noexcept {
        return bytes_.empty() ? StrView{} : StrView(bytes_.data(), bytes_.size());
    }

private:
    NativeCallFrame* frame_;
    LuaVector<char> bytes_;
};

[[noreturn]] void rethrowProtectedError(const NativeProtectedCallResult& call, StrView context) {
    if (call.values().empty()) {
        throw RuntimeError("table." + Str(context) + ": callback failed without an error object");
    }
    throw RuntimeError(call.values().front());
}

[[nodiscard]] bool callComparator(NativeCallFrame& frame, const Value& comparator, const Value& left,
                                  const Value& right) {
    const std::array<Value, 2> arguments{left, right};
    const NativeProtectedCallResult call = frame.protectedCall(comparator, arguments, nullptr, static_cast<usize>(1));
    if (!call.succeeded()) {
        rethrowProtectedError(call, "sort");
    }
    return !call.values().empty() && truthy(call.values().front());
}

[[nodiscard]] bool checkedSortLess(NativeCallFrame& frame, const Value* comparator, const Value& left,
                                   const Value& right, usize& comparisons) {
    if (comparisons >= frame.sortComparisonLimit()) {
        throw RuntimeError("table.sort: comparison limit exceeded");
    }
    ++comparisons;
    frame.consumeNativeWork();
    const bool result =
        comparator != nullptr ? callComparator(frame, *comparator, left, right) : frame.lessThan(left, right);
    if (result && comparator != nullptr) {
        if (comparisons >= frame.sortComparisonLimit()) {
            throw RuntimeError("table.sort: comparison limit exceeded");
        }
        ++comparisons;
        frame.consumeNativeWork();
        if (callComparator(frame, *comparator, right, left)) {
            throw RuntimeError("invalid order function for sorting");
        }
    }
    return result;
}

void safeMergeSort(NativeCallFrame& frame, LuaVector<Value>& values, const Value* comparator) {
    const usize size = values.size();
    usize comparisons = 0;
    if (size < 2) {
        if (size == 1 && comparator != nullptr &&
            checkedSortLess(frame, comparator, values.front(), values.front(), comparisons)) {
            throw RuntimeError("invalid order function for sorting");
        }
        return;
    }

    if (comparator != nullptr) {
        for (const Value& value : values) {
            if (checkedSortLess(frame, comparator, value, value, comparisons)) {
                throw RuntimeError("invalid order function for sorting");
            }
        }
    }

    LuaVector<Value> scratch = frame.makeValueBuffer();
    scratch.resize(size);
    for (usize width = 1; width != size; width = (width > size / 2) ? size : width * 2) {
        for (usize left = 0; left < size; left += width * 2) {
            const usize middle = std::min(left + width, size);
            const usize right = std::min(left + width * 2, size);
            usize first = left;
            usize second = middle;
            usize output = left;
            while (first < middle && second < right) {
                if (checkedSortLess(frame, comparator, values[second], values[first], comparisons)) {
                    scratch[output++] = values[second++];
                } else {
                    scratch[output++] = values[first++];
                }
            }
            while (first < middle) {
                scratch[output++] = values[first++];
            }
            while (second < right) {
                scratch[output++] = values[second++];
            }
        }
        values.swap(scratch);
    }
}

void tableInsert(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, "insert");
    Table& table = tableArgument(arguments, 0, "insert");
    const LuaInteger length = tableLength(table, "insert");
    if (length == std::numeric_limits<LuaInteger>::max()) {
        throw RuntimeError("table.insert: table length is out of range");
    }
    if (arguments.size() == 2) {
        frame.consumeNativeWork();
        table.set(arrayKey(length + 1), arguments.value(1));
        return;
    }

    const LuaInteger position = integerArgument(arguments, 1, "insert");
    if (position < 1 || position > length + 1) {
        argumentError(1, "table.insert", "position out of bounds");
    }
    const usize shifts = static_cast<usize>(length - position + 1);
    frame.consumeNativeWork(shifts + 1);
    for (LuaInteger index = length; index >= position; --index) {
        table.set(arrayKey(index + 1), table.get(arrayKey(index)));
    }
    table.set(arrayKey(position), arguments.value(2));
}

void tableRemove(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    Table& table = tableArgument(arguments, 0, "remove");
    const LuaInteger length = tableLength(table, "remove");
    const LuaInteger position = arguments.size() >= 2 ? integerArgument(arguments, 1, "remove") : length;
    if (position < 1 || position > length) {
        frame.results().addNil();
        return;
    }

    frame.consumeNativeWork(static_cast<usize>(length - position + 1));
    frame.results().addValue(table.get(arrayKey(position)));
    for (LuaInteger index = position; index < length; ++index) {
        table.set(arrayKey(index), table.get(arrayKey(index + 1)));
    }
    table.remove(arrayKey(length));
}

void tableConcat(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    Table& table = tableArgument(arguments, 0, "concat");
    Str separator;
    if (arguments.size() >= 2 && !arguments.value(1).isNil()) {
        const Opt<Str> converted = numericText(arguments.value(1), "concat");
        if (!converted) {
            throw RuntimeError("table.concat: separator must be a string or number");
        }
        separator = *converted;
    }
    const LuaInteger first = arguments.size() >= 3 ? integerArgument(arguments, 2, "concat") : LuaInteger{1};
    const LuaInteger last =
        arguments.size() >= 4 ? integerArgument(arguments, 3, "concat") : tableLength(table, "concat");

    TableOutput output(frame);
    if (first <= last) {
        LuaInteger index = first;
        for (;;) {
            if (index != first && !separator.empty()) {
                output.append(separator);
            }
            const Opt<Str> converted = numericText(table.get(arrayKey(index)), "concat");
            if (!converted) {
                throw RuntimeError("table.concat: invalid value (must be string or number)");
            }
            output.append(*converted);
            if (index == last) {
                break;
            }
            ++index;
        }
    } else {
        frame.consumeNativeWork();
    }
    frame.results().addString(output.view());
}

void tableSort(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    Table& table = tableArgument(arguments, 0, "sort");
    const usize length = table.length();
    if (length > frame.sortElementLimit()) {
        throw RuntimeError("table.sort: element limit exceeded");
    }
    const Value* comparator = arguments.size() >= 2 ? &functionArgument(arguments, 1, "sort") : nullptr;
    if (length > (std::numeric_limits<usize>::max() - 1) / 2) {
        throw RuntimeError("table.sort: element count is out of range");
    }
    frame.consumeNativeWork(length == 0 ? 1 : length * 2);

    LuaVector<Value> values = frame.makeValueBuffer();
    values.reserve(length);
    for (usize index = 0; index < length; ++index) {
        values.push_back(table.get(arrayKey(static_cast<LuaInteger>(index + 1))));
    }

    NativeValueRootScope roots = frame.rootValues(values);
    safeMergeSort(frame, values, comparator);
    for (usize index = 0; index < length; ++index) {
        table.set(arrayKey(static_cast<LuaInteger>(index + 1)), values[index]);
    }
}

void tableForeach(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    Table& table = tableArgument(arguments, 0, "foreach");
    const Value& callback = functionArgument(arguments, 1, "foreach");
    LuaVector<Value> entries = frame.makeValueBuffer();
    Value key;
    Value nextKey;
    Value nextValue;
    while (table.next(key, nextKey, nextValue)) {
        frame.consumeNativeWork();
        entries.push_back(nextKey);
        entries.push_back(nextValue);
        key = nextKey;
    }

    NativeValueRootScope roots = frame.rootValues(entries);
    for (usize index = 0; index < entries.size(); index += 2) {
        const std::array<Value, 2> nestedArguments{entries[index], entries[index + 1]};
        const NativeProtectedCallResult call =
            frame.protectedCall(callback, nestedArguments, nullptr, static_cast<usize>(1));
        if (!call.succeeded()) {
            rethrowProtectedError(call, "foreach");
        }
        if (!call.values().empty() && !call.values().front().isNil()) {
            frame.results().addValue(call.values().front());
            return;
        }
    }
}

void tableForeachi(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    Table& table = tableArgument(arguments, 0, "foreachi");
    const Value& callback = functionArgument(arguments, 1, "foreachi");
    const usize length = table.length();
    frame.consumeNativeWork(length == 0 ? 1 : length);

    LuaVector<Value> values = frame.makeValueBuffer();
    values.reserve(length);
    for (usize index = 0; index < length; ++index) {
        values.push_back(table.get(arrayKey(static_cast<LuaInteger>(index + 1))));
    }
    NativeValueRootScope roots = frame.rootValues(values);
    for (usize index = 0; index < length; ++index) {
        const std::array<Value, 2> nestedArguments{arrayKey(static_cast<LuaInteger>(index + 1)), values[index]};
        const NativeProtectedCallResult call =
            frame.protectedCall(callback, nestedArguments, nullptr, static_cast<usize>(1));
        if (!call.succeeded()) {
            rethrowProtectedError(call, "foreachi");
        }
        if (!call.values().empty() && !call.values().front().isNil()) {
            frame.results().addValue(call.values().front());
            return;
        }
    }
}

void tableMaxn(NativeCallFrame& frame) {
    Table& table = tableArgument(frame.arguments(), 0, "maxn");
    Value maximum(LuaInteger{0});
    Value key;
    Value nextKey;
    Value nextValue;
    while (table.next(key, nextKey, nextValue)) {
        frame.consumeNativeWork();
        if (nextKey.isNumeric() && frame.lessThan(maximum, nextKey)) {
            maximum = nextKey;
        }
        key = nextKey;
    }
    frame.results().addValue(maximum);
}

void tableGetn(NativeCallFrame& frame) {
    frame.results().addInteger(tableLength(tableArgument(frame.arguments(), 0, "getn"), "getn"));
}

void tablePack(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    if (arguments.size() > static_cast<usize>(std::numeric_limits<LuaInteger>::max())) {
        throw RuntimeError("table.pack: argument count is out of integer range");
    }
    frame.consumeNativeWork(arguments.size() == 0 ? 1 : arguments.size());
    Table& packed = frame.results().addTable();
    for (usize index = 0; index < arguments.size(); ++index) {
        packed.set(arrayKey(static_cast<LuaInteger>(index + 1)), arguments.value(index));
    }
    packed.set(frame.internString("n"), Value(static_cast<LuaInteger>(arguments.size())));
}

void tableUnpack(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    Table& table = tableArgument(arguments, 0, "unpack");
    const LuaInteger first =
        arguments.size() >= 2 && !arguments.value(1).isNil() ? integerArgument(arguments, 1, "unpack") : LuaInteger{1};
    const LuaInteger last = arguments.size() >= 3 && !arguments.value(2).isNil()
                                ? integerArgument(arguments, 2, "unpack")
                                : tableLength(table, "unpack");
    if (first > last) {
        frame.consumeNativeWork();
        return;
    }
    const u64 distance = static_cast<u64>(last) - static_cast<u64>(first);
    if (distance == std::numeric_limits<u64>::max() || distance >= static_cast<u64>(frame.resultLimit())) {
        throw RuntimeError("table.unpack: result count exceeds resource limit");
    }
    const usize count = static_cast<usize>(distance + 1);
    frame.consumeNativeWork(count);
    LuaInteger index = first;
    for (;;) {
        frame.results().addValue(table.get(arrayKey(index)));
        if (index == last) {
            break;
        }
        ++index;
    }
}

[[nodiscard]] LuaInteger offsetIndex(LuaInteger base, u64 offset) noexcept {
    return std::bit_cast<LuaInteger>(static_cast<u64>(base) + offset);
}

void tableMove(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 4, "move");
    Table& source = tableArgument(arguments, 0, "move");
    const LuaInteger first = integerArgument(arguments, 1, "move");
    const LuaInteger last = integerArgument(arguments, 2, "move");
    const LuaInteger target = integerArgument(arguments, 3, "move");
    Table& destination = arguments.size() >= 5 ? tableArgument(arguments, 4, "move") : source;

    if (first <= last) {
        const u64 distance = static_cast<u64>(last) - static_cast<u64>(first);
        if (distance == std::numeric_limits<u64>::max()) {
            throw RuntimeError("table.move: source range is too large");
        }
        const u64 count = distance + 1;
        const u64 targetCapacity = static_cast<u64>(std::numeric_limits<LuaInteger>::max()) - static_cast<u64>(target);
        if (count - 1 > targetCapacity) {
            throw RuntimeError("table.move: destination range out of bounds");
        }
        if (count > static_cast<u64>(std::numeric_limits<usize>::max())) {
            throw RuntimeError("table.move: source range is too large");
        }
        frame.consumeNativeWork(static_cast<usize>(count));

        if (&source == &destination && target > first && target <= last) {
            for (u64 offset = count; offset-- > 0;) {
                destination.set(arrayKey(offsetIndex(target, offset)),
                                source.get(arrayKey(offsetIndex(first, offset))));
            }
        } else {
            for (u64 offset = 0; offset < count; ++offset) {
                destination.set(arrayKey(offsetIndex(target, offset)),
                                source.get(arrayKey(offsetIndex(first, offset))));
            }
        }
    } else {
        frame.consumeNativeWork();
    }
    frame.results().addValue(Value(&destination));
}

constexpr std::array<std::pair<StrView, NativeFunction>, 11> TableFunctions{{
    {"insert", tableInsert},
    {"remove", tableRemove},
    {"concat", tableConcat},
    {"sort", tableSort},
    {"foreach", tableForeach},
    {"foreachi", tableForeachi},
    {"maxn", tableMaxn},
    {"getn", tableGetn},
    {"pack", tablePack},
    {"unpack", tableUnpack},
    {"move", tableMove},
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

void installTableLibrary(LuaState& state, Table& environment) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        environment.set(Value(global.getStringPool().intern("table")), Value(library));
        for (const auto& [name, callback] : TableFunctions) {
            registerFunction(state, environment, *library, name, callback);
        }
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);
}

} // namespace Lua
