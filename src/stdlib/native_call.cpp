/**
 * @file native_call.cpp
 * @brief Typed product standard-library call-frame implementation.
 */

#include "stdlib/native_call.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/buffer.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/thread.hpp"
#include "core/upvalue.hpp"
#include "core/userdata.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/execution_policy.hpp"
#include "runtime/standard_service_access.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/runtime_diagnostics.hpp"
#include "vm/vm_constants.hpp"
#include "vm/vm_internal.hpp"

#include <algorithm>
#include <cstring>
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

std::span<const Value> NativeArgumentReader::values() const noexcept {
    return *values_;
}

namespace {

GCObject* collectableObject(const Value& value) noexcept {
    if (value.isString()) {
        return value.asString();
    }
    if (value.isTable()) {
        return value.asTable();
    }
    if (value.isFunction()) {
        return value.asFunction();
    }
    if (value.isUserdata()) {
        return value.asUserdata();
    }
    if (value.isThread()) {
        return value.asThread();
    }
    return nullptr;
}

class NativeStackCheckpoint final {
public:
    explicit NativeStackCheckpoint(LuaState& state) noexcept : state_(&state), top_(state.getAbsoluteTop()) {}

    NativeStackCheckpoint(const NativeStackCheckpoint&) = delete;
    NativeStackCheckpoint& operator=(const NativeStackCheckpoint&) = delete;

    ~NativeStackCheckpoint() {
        Stack& stack = state_->getStack();
        const usize clearEnd = std::min(state_->getAbsoluteTop(), stack.size());
        for (usize slot = top_; slot < clearEnd; ++slot) {
            stack[slot] = Value();
        }
        state_->setAbsoluteTop(top_);
    }

    [[nodiscard]] usize top() const noexcept {
        return top_;
    }

private:
    LuaState* state_;
    usize top_;
};

} // namespace

NativeTemporaryValue::NativeTemporaryValue(LuaState& state, Value value, bool ownsExistingRoot)
    : state_(&state), value_(value), ownsRoot_(ownsExistingRoot) {
    GCObject* object = collectableObject(value_);
    if (object != nullptr && !ownsRoot_ && !state.getGlobalState().getGC().isRoot(object)) {
        GarbageCollector& gc = state.getGlobalState().getGC();
        try {
            gc.addRoot(object);
        } catch (...) {
            // A marking barrier can fail after insertion into the root list.
            gc.removeRoot(object);
            throw;
        }
        ownsRoot_ = true;
    }
}

NativeTemporaryValue::NativeTemporaryValue(NativeTemporaryValue&& other) noexcept
    : state_(other.state_), value_(other.value_), ownsRoot_(other.ownsRoot_) {
    other.ownsRoot_ = false;
}

NativeTemporaryValue::~NativeTemporaryValue() {
    if (ownsRoot_) {
        state_->getGlobalState().getGC().removeRoot(collectableObject(value_));
    }
}

NativeTemporaryValue NativeCallFrame::makeTemporaryTable() {
    Table* table = state_->getGlobalState().getGC().createRoot<Table>();
    NativeTemporaryValue result(*state_, Value(table), true);
    (void)state_->runAutomaticGcAssist();
    return result;
}

NativeTemporaryValue NativeCallFrame::makeTemporaryUserdata(usize size, TypeTag type) {
    Userdata* object = state_->getGlobalState().getGC().createRoot<Userdata>(size);
    object->tagRawData(type);
    NativeTemporaryValue result(*state_, Value(object), true);
    (void)state_->runAutomaticGcAssist();
    return result;
}

NativeTemporaryValue NativeCallFrame::rootValue(const Value& value) {
    NativeTemporaryValue result(*state_, value, false);
    (void)state_->runAutomaticGcAssist();
    return result;
}

NativeValueRootScope::NativeValueRootScope(LuaState& state, std::span<const Value> values)
    : state_(&state), top_(state.getAbsoluteTop()), end_(top_) {
    if (values.size() > std::numeric_limits<usize>::max() - top_) {
        throw StackOverflowError("stack overflow: native value root scope is too large");
    }
    state.getStack().checkLimit(top_ + values.size());
    try {
        for (const Value& value : values) {
            state.pushValue(value);
        }
        end_ = state.getAbsoluteTop();
    } catch (...) {
        Stack& stack = state.getStack();
        const usize clearEnd = std::min(state.getAbsoluteTop(), stack.size());
        for (usize slot = top_; slot < clearEnd; ++slot) {
            stack[slot] = Value();
        }
        state.setAbsoluteTop(top_);
        throw;
    }
}

NativeValueRootScope::NativeValueRootScope(NativeValueRootScope&& other) noexcept
    : state_(other.state_), top_(other.top_), end_(other.end_) {
    other.state_ = nullptr;
}

NativeValueRootScope::~NativeValueRootScope() {
    if (state_ == nullptr) {
        return;
    }
    Stack& stack = state_->getStack();
    const usize currentTop = std::min(state_->getAbsoluteTop(), stack.size());
    if (currentTop < end_) {
        const usize clearEnd = std::min(end_, stack.size());
        for (usize slot = top_; slot < clearEnd; ++slot) {
            stack[slot] = Value();
        }
        state_->setAbsoluteTop(top_);
        return;
    }
    const usize trailing = currentTop - end_;
    for (usize offset = 0; offset < trailing; ++offset) {
        stack[top_ + offset] = stack[end_ + offset];
    }
    for (usize slot = top_ + trailing; slot < currentTop; ++slot) {
        stack[slot] = Value();
    }
    state_->setAbsoluteTop(top_ + trailing);
}

NativeProtectedCallResult::NativeProtectedCallResult(LuaState& state, bool succeeded, LuaVector<Value>&& values)
    : state_(&state), succeeded_(succeeded), values_(std::move(values)),
      addedRoots_(LuaStdAllocator<GCObject*>(state.getGlobalState().getAllocator())) {
    GarbageCollector& gc = state.getGlobalState().getGC();
    try {
        addedRoots_.reserve(values_.size());
        for (const Value& value : values_) {
            GCObject* object = collectableObject(value);
            if (object != nullptr && !gc.isRoot(object)) {
                gc.addRoot(object);
                addedRoots_.push_back(object);
            }
        }
    } catch (...) {
        for (GCObject* object : addedRoots_) {
            gc.removeRoot(object);
        }
        throw;
    }
}

NativeProtectedCallResult::NativeProtectedCallResult(NativeProtectedCallResult&& other) noexcept
    : state_(other.state_), succeeded_(other.succeeded_), values_(std::move(other.values_)),
      addedRoots_(std::move(other.addedRoots_)) {
    other.state_ = nullptr;
}

NativeProtectedCallResult::~NativeProtectedCallResult() {
    if (state_ == nullptr) {
        return;
    }
    GarbageCollector& gc = state_->getGlobalState().getGC();
    for (GCObject* object : addedRoots_) {
        gc.removeRoot(object);
    }
}

bool NativeProtectedCallResult::succeeded() const noexcept {
    return succeeded_;
}

std::span<const Value> NativeProtectedCallResult::values() const noexcept {
    return values_;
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

Table& NativeResultBuilder::addTable() {
    GarbageCollector& gc = state_->getGlobalState().getGC();
    Table* table = gc.createRoot<Table>();
    try {
        addValue(Value(table));
    } catch (...) {
        gc.removeRoot(table);
        throw;
    }
    gc.removeRoot(table);
    return *table;
}

Userdata& NativeResultBuilder::addBuffer(usize size) {
    GarbageCollector& gc = state_->getGlobalState().getGC();
    Userdata* buffer = gc.createRoot<Userdata>(size);
    try {
        initializeBuffer(*buffer);
        addValue(Value(buffer));
    } catch (...) {
        gc.removeRoot(buffer);
        gc.destroyManagedObject(buffer);
        throw;
    }
    gc.removeRoot(buffer);
    return *buffer;
}

Userdata& NativeResultBuilder::addBuffer(std::span<const std::byte> bytes) {
    Userdata& buffer = addBuffer(bytes.size());
    if (!bytes.empty()) {
        std::memcpy(buffer.getData(), bytes.data(), bytes.size());
    }
    return buffer;
}

void NativeResultBuilder::addNativeFunction(NativeFunction function) {
    addNativeClosure(function, {});
}

void NativeResultBuilder::addNativeClosure(NativeFunction function, std::span<const Value> upvalues) {
    GarbageCollector& gc = state_->getGlobalState().getGC();
    Function* closure = gc.createRoot<Function>(function);
    try {
        closure->setEnv(environment_);
        for (const Value& value : upvalues) {
            Upvalue* upvalue = gc.createRoot<Upvalue>(value);
            try {
                closure->addUpvalue(upvalue);
            } catch (...) {
                gc.removeRoot(upvalue);
                throw;
            }
            gc.removeRoot(upvalue);
        }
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

NativeCallFrame::NativeCallFrame(LuaState& state, Function& function, Table* environment, usize argumentStart,
                                 i32 argumentCount)
    : state_(&state), function_(&function),
      argumentValues_(LuaStdAllocator<Value>(state.getGlobalState().getAllocator())), arguments_(argumentValues_),
      results_(state, environment) {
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

usize NativeCallFrame::diagnosticByteLimit() const noexcept {
    return state_->diagnosticByteLimit();
}

RuntimeDiagnosticSnapshot NativeCallFrame::diagnosticSnapshot(usize skip, usize maxFrames) {
    RuntimeDiagnosticSnapshot snapshot;
    captureRuntimeDiagnostics(*state_, function_->getEnv(), snapshot, diagnosticByteLimit(), skip, maxFrames);
    consumeNativeWork(snapshot.inspectedFrames + snapshot.logicalBytes + 1);
    return snapshot;
}

usize NativeCallFrame::stringOutputLimit() const noexcept {
    const ResourcePolicy& policy = state_->getGlobalState().getResourcePolicy();
    return std::min(policy.maxStringBytes, policy.maxOutputBytes);
}

usize NativeCallFrame::patternStepLimit() const noexcept {
    return state_->getGlobalState().getResourcePolicy().maxPatternSteps;
}

usize NativeCallFrame::bufferByteLimit() const noexcept {
    return state_->getGlobalState().getResourcePolicy().maxOutputBytes;
}

usize NativeCallFrame::jsonInputLimit() const noexcept {
    return state_->getGlobalState().getResourcePolicy().maxJsonInputBytes;
}
usize NativeCallFrame::jsonOutputLimit() const noexcept {
    return std::min(stringOutputLimit(), state_->getGlobalState().getResourcePolicy().maxJsonOutputBytes);
}
usize NativeCallFrame::jsonDepthLimit() const noexcept {
    return state_->getGlobalState().getResourcePolicy().maxJsonDepth;
}
usize NativeCallFrame::jsonNodeLimit() const noexcept {
    return state_->getGlobalState().getResourcePolicy().maxJsonNodes;
}
LuaInteger NativeCallFrame::currentTimeMilliseconds() {
    auto* access = state_->getGlobalState().getStandardServiceAccess();
    if (access == nullptr)
        throw RuntimeError("time.now_ms: clock service is not granted");
    return access->nowMilliseconds(function_->getEnv());
}
void NativeCallFrame::emitLog(luax::LogLevel level, StrView event, std::span<const Value> fields) {
    auto* access = state_->getGlobalState().getStandardServiceAccess();
    if (access == nullptr)
        throw RuntimeError("log: log service is not granted");
    access->emitLog(function_->getEnv(), level, event, fields);
}

LuaVector<Value> NativeCallFrame::makeValueBuffer() const {
    return LuaVector<Value>(LuaStdAllocator<Value>(state_->getGlobalState().getAllocator()));
}

LuaVector<char> NativeCallFrame::makeByteBuffer() const {
    return LuaVector<char>(LuaStdAllocator<char>(state_->getGlobalState().getAllocator()));
}

NativeValueRootScope NativeCallFrame::rootValues(std::span<const Value> values) {
    return NativeValueRootScope(*state_, values);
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

Value NativeCallFrame::index(const Value& object, const Value& key) {
    Value result;
    VM::detail::gettable(state_, object, key, result);
    return result;
}

bool NativeCallFrame::lessThan(const Value& left, const Value& right) {
    return VM::detail::lessThan(state_, left, right);
}

usize NativeCallFrame::sortElementLimit() const noexcept {
    return state_->getGlobalState().getResourcePolicy().maxSortElements;
}

usize NativeCallFrame::sortComparisonLimit() const noexcept {
    return state_->getGlobalState().getResourcePolicy().maxSortComparisons;
}

Value NativeCallFrame::upvalue(usize index) const {
    Upvalue* upvalue = function_->getUpvalue(index);
    if (upvalue == nullptr || !upvalue->isClosed()) {
        throw RuntimeError("typed native closure upvalue is missing or open");
    }
    return upvalue->getValue(state_->getStack());
}

void NativeCallFrame::setUpvalue(usize index, const Value& value) {
    Upvalue* upvalue = function_->getUpvalue(index);
    if (upvalue == nullptr || !upvalue->isClosed()) {
        throw RuntimeError("typed native closure upvalue is missing or open");
    }
    upvalue->setValue(state_->getStack(), value);
}

NativeProtectedCallResult NativeCallFrame::protectedCall(const Value& callable, std::span<const Value> arguments,
                                                         const Value* errorHandler, Opt<usize> expectedResults) {
    if (arguments.size() > static_cast<usize>(std::numeric_limits<i32>::max())) {
        throw RuntimeError("typed protected call has too many arguments");
    }
    if (expectedResults &&
        (*expectedResults > resultLimit() || *expectedResults > static_cast<usize>(std::numeric_limits<i32>::max()))) {
        throw RuntimeError("typed protected call has too many requested results");
    }
    consumeNativeWork(arguments.size() + 1);

    NativeStackCheckpoint checkpoint(*state_);
    i32 errorHandlerIndex = 0;
    usize resultStart = checkpoint.top();
    if (errorHandler != nullptr) {
        const usize base = state_->getCurrentCallInfo().base;
        if (checkpoint.top() < base || checkpoint.top() - base >= static_cast<usize>(std::numeric_limits<i32>::max())) {
            throw RuntimeError("typed protected call error-handler index is out of range");
        }
        errorHandlerIndex = static_cast<i32>(checkpoint.top() - base + 1);
        state_->pushValue(*errorHandler);
        ++resultStart;
    }
    state_->pushValue(callable);
    for (const Value& argument : arguments) {
        state_->pushValue(argument);
    }

    const i32 requested = expectedResults ? static_cast<i32>(*expectedResults) : MULTRET;
    const i32 status = state_->pcall(static_cast<i32>(arguments.size()), requested, errorHandlerIndex);
    const usize top = state_->getAbsoluteTop();
    if (top < resultStart) {
        throw RuntimeError("typed protected call produced an invalid result window");
    }
    const usize valueCount = top - resultStart;
    if (valueCount > resultLimit()) {
        throw RuntimeError("typed protected call returned too many results");
    }

    LuaVector<Value> values(LuaStdAllocator<Value>(state_->getGlobalState().getAllocator()));
    values.reserve(valueCount);
    for (usize index = resultStart; index < top; ++index) {
        values.push_back(state_->getStack()[index]);
    }
    return NativeProtectedCallResult(*state_, status == LUA_OK, std::move(values));
}

[[noreturn]] void NativeCallFrame::raiseError(const Value& error, LuaInteger level) {
    if (level > 0 && error.isString() && error.asString() != nullptr) {
        const Str prefix = errorSourcePrefix(state_, level);
        if (!prefix.empty()) {
            throw RuntimeError(internString(prefix + Str(error.asString()->view())));
        }
    }
    throw RuntimeError(error);
}

LuaNumber NativeCallFrame::randomUnitInterval() noexcept {
    return state_->getGlobalState().getRandom().unitInterval();
}

u64 NativeCallFrame::randomBounded(u64 bound) noexcept {
    return state_->getGlobalState().getRandom().bounded(bound);
}

u64 NativeCallFrame::nextRandomU64() noexcept {
    return state_->getGlobalState().getRandom().nextU64();
}

void NativeCallFrame::seedRandom(u64 seed) noexcept {
    state_->getGlobalState().getRandom().seed(seed);
}

} // namespace Lua
