#include "stdlib/log_library.hpp"
#include "stdlib/library_install.hpp"
#include "stdlib/native_call.hpp"
#include "common/lua_error.hpp"
#include <array>
#include <cmath>

namespace luax::core {
namespace {
void emit(NativeCallFrame& frame, luax::LogLevel level) {
    const auto& args = frame.arguments();
    if (args.size() < 1 || args.size() > 2 || !args.value(0).isString())
        throw RuntimeError("log: expected event string and optional fields table");
    const auto event = args.value(0).asString()->view();
    auto fields = frame.makeValueBuffer();
    frame.consumeNativeWork(1);
    if (args.size() == 2 && !args.value(1).isNil()) {
        if (!args.value(1).isTable())
            throw RuntimeError("log: fields must be a table");
        frame.consumeNativeWork(args.value(1).asTable()->rawTraversalWork());
        Value key, next, value;
        while (args.value(1).asTable()->next(key, next, value)) {
            frame.consumeNativeWork(1);
            if (fields.size() >= 64)
                throw RuntimeError("log: at most 32 fields are supported");
            if (!next.isString())
                throw RuntimeError("log: field keys must be strings");
            if (!value.isBoolean() && !value.isInteger() && !value.isString() &&
                !(value.isNumber() && std::isfinite(value.asNumber())))
                throw RuntimeError("log: fields must be boolean, integer, finite number, or string");
            fields.push_back(next);
            fields.push_back(value);
            key = next;
        }
    }
    frame.emitLog(level, event, fields);
}
void debug(NativeCallFrame& f) {
    emit(f, luax::LogLevel::debug);
}
void info(NativeCallFrame& f) {
    emit(f, luax::LogLevel::info);
}
void warn(NativeCallFrame& f) {
    emit(f, luax::LogLevel::warn);
}
void error(NativeCallFrame& f) {
    emit(f, luax::LogLevel::error);
}
} // 命名空间
void installLogLibrary(LuaState& state, Table& environment) {
    const luax::Arr<std::pair<StrView, NativeFunction>, 4> functions{
        {{"debug", debug}, {"info", info}, {"warn", warn}, {"error", error}}};
    installNativeLibrary(state, environment, "log", functions);
}
} // 命名空间 luax::core
