#pragma once

/**
 * @file native_call.hpp
 * @brief Typed argument and result boundary for product standard-library calls.
 */

#include "common/types.hpp"
#include "core/value.hpp"
#include "runtime/lua_allocator.hpp"
#include "stdlib/native_function.hpp"

namespace Lua {

class LuaState;
class Table;

/** Read-only, zero-based view of arguments detached from VM stack indexing. */
class NativeArgumentReader final {
public:
    [[nodiscard]] usize size() const noexcept;
    [[nodiscard]] const Value& value(usize index) const;

private:
    friend class NativeCallFrame;
    explicit NativeArgumentReader(const LuaVector<Value>& values) noexcept;

    const LuaVector<Value>* values_;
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
    NativeCallFrame(LuaState& state, Table* environment, usize argumentStart, i32 argumentCount);

    NativeCallFrame(const NativeCallFrame&) = delete;
    NativeCallFrame& operator=(const NativeCallFrame&) = delete;

    [[nodiscard]] const NativeArgumentReader& arguments() const noexcept;
    [[nodiscard]] NativeResultBuilder& results() noexcept;

    /** Charge deterministic work performed inside a native implementation. */
    void consumeNativeWork(usize units = 1);

    /** Maximum values one native invocation may publish. */
    [[nodiscard]] usize resultLimit() const noexcept;

    /** Create an interned VM string value without exposing the string pool. */
    [[nodiscard]] Value internString(StrView value);

    /** Read an object's effective metatable through a value-only service. */
    [[nodiscard]] Value metatable(const Value& value) const noexcept;

private:
    LuaState* state_;
    LuaVector<Value> argumentValues_;
    NativeArgumentReader arguments_;
    NativeResultBuilder results_;
};

} // namespace Lua
