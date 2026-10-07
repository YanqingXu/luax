#pragma once

/**
 * @file native_call.hpp
 * @brief Typed argument and result boundary for product standard-library calls.
 */

#include "common/types.hpp"
#include "core/value.hpp"
#include "gc/root.hpp"
#include "runtime/lua_allocator.hpp"
#include "stdlib/native_function.hpp"
#include "vm/runtime_diagnostics.hpp"
#include <luax/StandardServices.hpp>

#include <span>

namespace Lua {

class LuaState;
class Table;
class GCObject;
class Function;
class Userdata;

/** A native temporary with its own root lifetime, even when another scope holds the same value. */
class NativeTemporaryValue final {
public:
    NativeTemporaryValue(const NativeTemporaryValue&) = delete;
    NativeTemporaryValue& operator=(const NativeTemporaryValue&) = delete;
    NativeTemporaryValue(NativeTemporaryValue&& other) noexcept = default;
    NativeTemporaryValue& operator=(NativeTemporaryValue&&) = delete;
    ~NativeTemporaryValue() = default;
    [[nodiscard]] const Value& value() const noexcept {
        return value_;
    }

private:
    friend class NativeCallFrame;
    NativeTemporaryValue(LuaState& state, Value value, bool ownsExistingRoot);
    Value value_;
    GcRoot root_;
};

/** Temporarily keeps a value snapshot on the VM root stack without exposing stack operations. */
class NativeValueRootScope final {
public:
    NativeValueRootScope(const NativeValueRootScope&) = delete;
    NativeValueRootScope& operator=(const NativeValueRootScope&) = delete;
    NativeValueRootScope(NativeValueRootScope&& other) noexcept;
    NativeValueRootScope& operator=(NativeValueRootScope&&) = delete;
    ~NativeValueRootScope();

private:
    friend class NativeCallFrame;
    NativeValueRootScope(LuaState& state, std::span<const Value> values);

    LuaState* state_;
    usize top_;
    usize end_;
};

/** Read-only, zero-based view of arguments detached from VM stack indexing. */
class NativeArgumentReader final {
public:
    [[nodiscard]] usize size() const noexcept;
    [[nodiscard]] const Value& value(usize index) const;
    [[nodiscard]] std::span<const Value> values() const noexcept;

private:
    friend class NativeCallFrame;
    explicit NativeArgumentReader(const LuaVector<Value>& values) noexcept;

    const LuaVector<Value>* values_;
};

/** Values returned by one protected typed nested call, rooted independently of other result objects. */
class NativeProtectedCallResult final {
public:
    NativeProtectedCallResult(const NativeProtectedCallResult&) = delete;
    NativeProtectedCallResult& operator=(const NativeProtectedCallResult&) = delete;
    NativeProtectedCallResult(NativeProtectedCallResult&& other) noexcept = default;
    NativeProtectedCallResult& operator=(NativeProtectedCallResult&&) = delete;
    ~NativeProtectedCallResult() = default;

    [[nodiscard]] bool succeeded() const noexcept;
    [[nodiscard]] std::span<const Value> values() const noexcept;

private:
    friend class NativeCallFrame;
    NativeProtectedCallResult(LuaState& state, bool succeeded, LuaVector<Value>&& values);

    bool succeeded_;
    LuaVector<Value> values_;
    LuaVector<GcRoot> roots_;
};

/** Publishes native results while keeping return-count bookkeeping inside the VM. */
class NativeResultBuilder final {
public:
    void addValue(const Value& value);
    void addNil();
    void addBoolean(bool value);
    void addNumber(LuaNumber value);
    void addInteger(LuaInteger value);
    void addString(StrView value);
    [[nodiscard]] Table& addTable();
    [[nodiscard]] Userdata& addBuffer(usize size);
    [[nodiscard]] Userdata& addBuffer(std::span<const std::byte> bytes);
    void addNativeFunction(NativeFunction function);
    void addNativeClosure(NativeFunction function, std::span<const Value> upvalues);

    [[nodiscard]] usize size() const noexcept;

private:
    friend class NativeCallFrame;
    explicit NativeResultBuilder(LuaState& state, Table* environment) noexcept;

    LuaState* state_;
    Table* environment_;
    usize size_ = 0;
};

/** One synchronous VM-owned native invocation. */
class NativeCallFrame final {
public:
    NativeCallFrame(LuaState& state, Function& function, Table* environment, usize argumentStart, i32 argumentCount);

    NativeCallFrame(const NativeCallFrame&) = delete;
    NativeCallFrame& operator=(const NativeCallFrame&) = delete;

    [[nodiscard]] const NativeArgumentReader& arguments() const noexcept;
    [[nodiscard]] NativeResultBuilder& results() noexcept;

    /** Charge deterministic work performed inside a native implementation. */
    void consumeNativeWork(usize units = 1);

    /** Maximum values one native invocation may publish. */
    [[nodiscard]] usize resultLimit() const noexcept;

    [[nodiscard]] usize diagnosticByteLimit() const noexcept;
    [[nodiscard]] RuntimeDiagnosticSnapshot diagnosticSnapshot(usize skip = 0,
                                                               usize maxFrames = RuntimeDiagnosticSnapshot::MaxFrames);

    /** Maximum deterministic string/pattern work admitted by the active runtime policy. */
    [[nodiscard]] usize stringOutputLimit() const noexcept;
    [[nodiscard]] usize patternStepLimit() const noexcept;
    [[nodiscard]] usize bufferByteLimit() const noexcept;
    [[nodiscard]] usize jsonInputLimit() const noexcept;
    [[nodiscard]] usize jsonOutputLimit() const noexcept;
    [[nodiscard]] usize jsonDepthLimit() const noexcept;
    [[nodiscard]] usize jsonNodeLimit() const noexcept;

    [[nodiscard]] LuaInteger currentTimeMilliseconds();
    void emitLog(luax::LogLevel level, StrView event, std::span<const Value> fields);

    /** Allocator-backed transient buffers for deterministic native implementations. */
    [[nodiscard]] LuaVector<Value> makeValueBuffer() const;
    [[nodiscard]] LuaVector<char> makeByteBuffer() const;

    /** Root a transient value snapshot until the returned scope is destroyed. */
    [[nodiscard]] NativeValueRootScope rootValues(std::span<const Value> values);

    /** Build composite results without publishing extra return values or exposing GC/state APIs. */
    [[nodiscard]] NativeTemporaryValue makeTemporaryTable();
    [[nodiscard]] NativeTemporaryValue makeTemporaryUserdata(usize size, TypeTag type);
    [[nodiscard]] NativeTemporaryValue rootValue(const Value& value);

    /** Create an interned VM string value without exposing the string pool. */
    [[nodiscard]] Value internString(StrView value);

    /** Read an object's effective metatable through a value-only service. */
    [[nodiscard]] Value metatable(const Value& value) const noexcept;

    /** Resolve one indexed value, including the normal language metamethod path. */
    [[nodiscard]] Value index(const Value& object, const Value& key);

    /** Apply the language's normal less-than semantics without exposing VM state. */
    [[nodiscard]] bool lessThan(const Value& left, const Value& right);

    /** Active deterministic sort limits. */
    [[nodiscard]] usize sortElementLimit() const noexcept;
    [[nodiscard]] usize sortComparisonLimit() const noexcept;

    /** Read or update a closed typed-native closure upvalue without exposing the VM stack. */
    [[nodiscard]] Value upvalue(usize index) const;
    void setUpvalue(usize index, const Value& value);

    /**
     * Invoke a value under the VM protected-call contract without exposing stack effects.
     * A missing expectedResults keeps all results; an explicit count pads or truncates.
     */
    [[nodiscard]] NativeProtectedCallResult protectedCall(const Value& callable, std::span<const Value> arguments = {},
                                                          const Value* errorHandler = nullptr,
                                                          Opt<usize> expectedResults = std::nullopt);

    /** Raise a value error, adding the requested Lua source location only to string values. */
    [[noreturn]] void raiseError(const Value& error, LuaInteger level = 1);

    /** Deterministic isolate-owned random stream services for the strict math library. */
    [[nodiscard]] LuaNumber randomUnitInterval() noexcept;
    [[nodiscard]] u64 randomBounded(u64 bound) noexcept;
    [[nodiscard]] u64 nextRandomU64() noexcept;
    void seedRandom(u64 seed) noexcept;

private:
    LuaState* state_;
    Function* function_;
    LuaVector<Value> argumentValues_;
    NativeArgumentReader arguments_;
    NativeResultBuilder results_;
};

} // namespace Lua
