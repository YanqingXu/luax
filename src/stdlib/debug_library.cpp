#include "stdlib/debug_library.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_call.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace Lua {
namespace {

usize readLevel(const NativeArgumentReader& arguments, usize index, StrView name) {
    if (index >= arguments.size() || arguments.value(index).isNil())
        return 1;
    const Value& value = arguments.value(index);
    if (!value.isInteger() || value.asInteger() < 1)
        throw RuntimeError(badArgumentMessage(index, name, "positive integer level expected"));
    const u64 level = static_cast<u64>(value.asInteger());
    return level > RuntimeDiagnosticSnapshot::MaxFrames ? RuntimeDiagnosticSnapshot::MaxFrames + 1
                                                        : static_cast<usize>(level);
}

void debugInfo(NativeCallFrame& frame) {
    const auto& arguments = frame.arguments();
    if (arguments.size() > 1)
        throw RuntimeError("debug.info: too many arguments");
    const usize level = readLevel(arguments, 0, "debug.info");
    const RuntimeDiagnosticSnapshot snapshot = frame.diagnosticSnapshot(level - 1, 1);
    if (snapshot.size == 0) {
        frame.results().addNil();
        return;
    }
    const auto& source = snapshot.frames[0];
    Table& result = frame.results().addTable();
    auto textField = [&](StrView name, StrView text) {
        const auto key = frame.rootValue(frame.internString(name));
        const auto value = frame.rootValue(frame.internString(text));
        result.set(key.value(), value.value());
    };
    textField("source", source.sourceView());
    const auto lineKey = frame.rootValue(frame.internString("line"));
    result.set(lineKey.value(), Value(static_cast<LuaInteger>(source.line)));
    textField("name", source.functionView());
    result.makeReadOnly();
}

void debugTraceback(NativeCallFrame& frame) {
    const auto& arguments = frame.arguments();
    if (arguments.size() > 2)
        throw RuntimeError("debug.traceback: too many arguments");
    StrView message;
    if (arguments.size() != 0 && !arguments.value(0).isNil()) {
        if (!arguments.value(0).isString())
            throw RuntimeError(badArgumentMessage(0, "debug.traceback", "string expected"));
        message = arguments.value(0).asString()->view();
    }
    const usize level = readLevel(arguments, 1, "debug.traceback");
    const RuntimeDiagnosticSnapshot snapshot = frame.diagnosticSnapshot(level - 1);
    const usize limit = std::min(frame.diagnosticByteLimit(), frame.stringOutputLimit());
    auto output = frame.makeByteBuffer();
    output.reserve(std::min<usize>(limit, snapshot.logicalBytes + std::min(message.size(), limit) + 32));
    bool truncated = snapshot.truncated;
    auto append = [&](StrView text) {
        const usize count = std::min(text.size(), limit - output.size());
        output.insert(output.end(), text.begin(), text.begin() + static_cast<std::ptrdiff_t>(count));
        truncated = truncated || count < text.size();
    };
    if (!message.empty()) {
        append(message);
        append("\n");
    }
    append("stack traceback:");
    for (usize index = 0; index < snapshot.size && output.size() < limit; ++index) {
        const auto& entry = snapshot.frames[index];
        append("\n\t");
        append(entry.sourceView());
        append(":");
        std::array<char, 16> number{};
        const auto encoded = std::to_chars(number.data(), number.data() + number.size(), entry.line);
        append({number.data(), static_cast<usize>(encoded.ptr - number.data())});
        append(" in ");
        append(entry.functionView());
    }
    if (truncated && limit >= 3) {
        if (output.size() > limit - 3)
            output.resize(limit - 3);
        append("...");
    }
    frame.consumeNativeWork(output.size() + 1);
    frame.results().addString(output.empty() ? StrView{} : StrView(output.data(), output.size()));
}

} // namespace

void installDebugLibrary(LuaState& state, Table& environment) {
    auto& global = state.getGlobalState();
    auto& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        constexpr std::array<std::pair<StrView, NativeFunction>, 2> functions{
            {{"traceback", debugTraceback}, {"info", debugInfo}}};
        for (const auto& [name, callback] : functions) {
            Function* function = gc.createRoot<Function>(callback);
            try {
                function->setEnv(&environment);
                library->set(Value(global.getStringPool().intern(name)), Value(function));
            } catch (...) {
                gc.removeRoot(function);
                throw;
            }
            gc.removeRoot(function);
        }
        library->makeReadOnly();
        environment.set(Value(global.getStringPool().intern("debug")), Value(library));
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);
}

} // namespace Lua
