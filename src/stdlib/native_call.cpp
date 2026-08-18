/**
 * @file native_call.cpp
 * @brief Typed product standard-library call-frame implementation.
 */

#include "stdlib/native_call.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/table.hpp"
#include "core/userdata.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/execution_policy.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <limits>
#include <stdexcept>

namespace Lua {

NativeArgumentReader::NativeArgumentReader(const LuaVector<Value>& values) noexcept : values_(&values) {}

usize NativeArgumentReader::size() const noexcept {
    return values_->size();
}

const Value& NativeArgumentReader::value(usize index) const {
    if (index >= values_->size()) {
        throw std::out_of_range("native argument index is out of range");
    }
    return (*values_)[index];
}

NativeResultBuilder::NativeResultBuilder(LuaState& state, Table* environment) noexcept
    : state_(&state), environment_(environment) {}

void NativeResultBuilder::addValue(const Value& value) {
    state_->pushValue(value);
    ++size_;
}

void NativeResultBuilder::addNil() {
    addValue(Value());
}

void NativeResultBuilder::addBoolean(bool value) {
    addValue(Value(value));
}

void NativeResultBuilder::addNumber(LuaNumber value) {
    addValue(Value(value));
}

void NativeResultBuilder::addInteger(LuaInteger value) {
    addValue(Value(value));
}

void NativeResultBuilder::addString(StrView value) {
    addValue(Value(state_->getGlobalState().getStringPool().intern(value)));
}

void NativeResultBuilder::addNativeFunction(NativeFunction function) {
    GarbageCollector& gc = state_->getGlobalState().getGC();
    Function* closure = gc.createRoot<Function>(function);
    try {
        closure->setEnv(environment_);
        addValue(Value(closure));
    } catch (...) {
        gc.removeRoot(closure);
        throw;
    }
    gc.removeRoot(closure);
}

usize NativeResultBuilder::size() const noexcept {
    return size_;
}

NativeCallFrame::NativeCallFrame(LuaState& state, Table* environment, usize argumentStart, i32 argumentCount)
    : state_(&state), argumentValues_(LuaStdAllocator<Value>(state.getGlobalState().getAllocator())),
      arguments_(argumentValues_), results_(state, environment) {
    if (argumentCount < 0) {
        throw RuntimeError("VM native call received a negative argument count");
    }

    const usize count = static_cast<usize>(argumentCount);
    if (argumentStart > state.getAbsoluteTop() || count > state.getAbsoluteTop() - argumentStart) {
        throw RuntimeError("VM native call argument window is out of range");
    }

    argumentValues_.reserve(count);
    for (usize index = 0; index < count; ++index) {
        argumentValues_.push_back(state.getStack().at(argumentStart + index));
    }
}

const NativeArgumentReader& NativeCallFrame::arguments() const noexcept {
    return arguments_;
}

NativeResultBuilder& NativeCallFrame::results() noexcept {
    return results_;
}

void NativeCallFrame::consumeNativeWork(usize units) {
    using NativeWorkCount = ExecutionPolicy::NativeWorkCount;
    if (units > static_cast<usize>(std::numeric_limits<NativeWorkCount>::max())) {
        throw RuntimeError("native work charge is out of range");
    }
    state_->consumeNativeWork(static_cast<NativeWorkCount>(units));
}

usize NativeCallFrame::resultLimit() const noexcept {
    return state_->getGlobalState().getResourcePolicy().maxReturnValues;
}

Value NativeCallFrame::internString(StrView value) {
    return Value(state_->getGlobalState().getStringPool().intern(value));
}

Value NativeCallFrame::metatable(const Value& value) const noexcept {
    Table* metatable = nullptr;
    if (value.isTable()) {
        metatable = value.asTable()->getMetatable();
    } else if (value.isUserdata()) {
        metatable = value.asUserdata()->getMetatable();
    } else {
        metatable = state_->getGlobalState().getMetatable(value.getType());
    }
    return metatable != nullptr ? Value(metatable) : Value();
}

} // namespace Lua
