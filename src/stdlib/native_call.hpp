#pragma once

/**
 * @file native_call.hpp
 * @brief Typed argument and result boundary for product standard-library calls.
 */

#include "common/types.hpp"
#include "core/value.hpp"
#include "runtime/lua_allocator.hpp"
#include "stdlib/native_function.hpp"

#include <span>

namespace Lua {

class LuaState;
class Table;
class GCObject;
class Function;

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

/** GC-rooted value results returned by one protected typed nested call. */
class NativeProtectedCallResult final {
public:
    NativeProtectedCallResult(const NativeProtectedCallResult&) = delete;
    NativeProtectedCallResult& operator=(const NativeProtectedCallResult&) = delete;
    NativeProtectedCallResult(NativeProtectedCallResult&& other) noexcept;
    NativeProtectedCallResult& operator=(NativeProtectedCallResult&&) = delete;
    ~NativeProtectedCallResult();

    [[nodiscard]] bool succeeded() const noexcept;
    [[nodiscard]] std::span<const Value> values() const noexcept;

private:
    friend class NativeCallFrame;
    NativeProtectedCallResult(LuaState& state, bool succeeded, LuaVector<Value>&& values);

    LuaState* state_;
    bool succeeded_;
    LuaVector<Value> values_;
    LuaVector<GCObject*> addedRoots_;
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

    /** Maximum deterministic string/pattern work admitted by the active runtime policy. */
    [[nodiscard]] usize stringOutputLimit() const noexcept;
    [[nodiscard]] usize patternStepLimit() const noexcept;

    /** Create an interned VM string value without exposing the string pool. */
    [[nodiscard]] Value internString(StrView value);

    /** Read an object's effective metatable through a value-only service. */
    [[nodiscard]] Value metatable(const Value& value) const noexcept;

    /** Resolve one indexed value, including the normal language metamethod path. */
    [[nodiscard]] Value index(const Value& object, const Value& key);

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
