#pragma once

/**
 * @file native_call.hpp
 * @brief 产品标准库调用的类型化参数与结果边界。
 */

#include "common/lua_types.hpp"
#include "core/value.hpp"
#include "gc/root.hpp"
#include "runtime/lua_allocator.hpp"
#include "stdlib/native_function.hpp"
#include "vm/runtime_diagnostics.hpp"
#include <luax/StandardServices.hpp>

#include <span>

namespace luax::core {

class LuaState;
class Table;
class GCObject;
class Function;
class Userdata;

/** 拥有独立根生命周期的原生临时值，即使其他作用域也持有同一值。 */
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

/** 暂时将值快照保留在 VM 根栈上，不暴露栈操作。 */
class NativeValueRootScope final {
public:
    NativeValueRootScope(const NativeValueRootScope&) = delete;
    NativeValueRootScope& operator=(const NativeValueRootScope&) = delete;
    NativeValueRootScope(NativeValueRootScope&& other) noexcept;
    NativeValueRootScope& operator=(NativeValueRootScope&&) = delete;
    ~NativeValueRootScope();

private:
    friend class NativeCallFrame;
    NativeValueRootScope(LuaState& state, luax::Span<const Value> values);

    LuaState* state_;
    usize top_;
    usize end_;
};

/** 只读、从零开始的参数视图，与 VM 栈索引分离。 */
class NativeArgumentReader final {
public:
    [[nodiscard]] usize size() const noexcept;
    [[nodiscard]] const Value& value(usize index) const;
    [[nodiscard]] luax::Span<const Value> values() const noexcept;

private:
    friend class NativeCallFrame;
    explicit NativeArgumentReader(const LuaVector<Value>& values) noexcept;

    const LuaVector<Value>* values_;
};

/** 单次受保护类型化嵌套调用的返回值，其根独立于其他结果对象。 */
class NativeProtectedCallResult final {
public:
    NativeProtectedCallResult(const NativeProtectedCallResult&) = delete;
    NativeProtectedCallResult& operator=(const NativeProtectedCallResult&) = delete;
    NativeProtectedCallResult(NativeProtectedCallResult&& other) noexcept = default;
    NativeProtectedCallResult& operator=(NativeProtectedCallResult&&) = delete;
    ~NativeProtectedCallResult() = default;

    [[nodiscard]] bool succeeded() const noexcept;
    [[nodiscard]] luax::Span<const Value> values() const noexcept;

private:
    friend class NativeCallFrame;
    NativeProtectedCallResult(LuaState& state, bool succeeded, LuaVector<Value>&& values);

    bool succeeded_;
    LuaVector<Value> values_;
    LuaVector<GcRoot> roots_;
};

/** 发布原生结果，同时将返回值计数维护留在 VM 内部。 */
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
    [[nodiscard]] Userdata& addBuffer(luax::Span<const std::byte> bytes);
    void addNativeFunction(NativeFunction function);
    void addNativeClosure(NativeFunction function, luax::Span<const Value> upvalues);

    [[nodiscard]] usize size() const noexcept;

private:
    friend class NativeCallFrame;
    explicit NativeResultBuilder(LuaState& state, Table* environment) noexcept;

    LuaState* state_;
    Table* environment_;
    usize size_ = 0;
};

/** 由 VM 管理的单次同步原生调用。 */
class NativeCallFrame final {
public:
    NativeCallFrame(LuaState& state, Function& function, Table* environment, usize argumentStart, i32 argumentCount);

    NativeCallFrame(const NativeCallFrame&) = delete;
    NativeCallFrame& operator=(const NativeCallFrame&) = delete;

    [[nodiscard]] const NativeArgumentReader& arguments() const noexcept;
    [[nodiscard]] NativeResultBuilder& results() noexcept;

    /** 对原生实现内部执行的确定性工作计费。 */
    void consumeNativeWork(usize units = 1);

    /** 单次原生调用可发布的最大值数量。 */
    [[nodiscard]] usize resultLimit() const noexcept;

    [[nodiscard]] usize diagnosticByteLimit() const noexcept;
    [[nodiscard]] RuntimeDiagnosticSnapshot diagnosticSnapshot(usize skip = 0,
                                                               usize maxFrames = RuntimeDiagnosticSnapshot::MaxFrames);

    /** 当前运行时策略允许的最大确定性字符串或模式工作量。 */
    [[nodiscard]] usize stringOutputLimit() const noexcept;
    [[nodiscard]] usize patternStepLimit() const noexcept;
    [[nodiscard]] usize bufferByteLimit() const noexcept;
    [[nodiscard]] usize jsonInputLimit() const noexcept;
    [[nodiscard]] usize jsonOutputLimit() const noexcept;
    [[nodiscard]] usize jsonDepthLimit() const noexcept;
    [[nodiscard]] usize jsonNodeLimit() const noexcept;

    [[nodiscard]] LuaInteger currentTimeMilliseconds();
    void emitLog(luax::LogLevel level, StrView event, luax::Span<const Value> fields);

    /** 由分配器支持的临时缓冲区，供确定性原生实现使用。 */
    [[nodiscard]] LuaVector<Value> makeValueBuffer() const;
    [[nodiscard]] LuaVector<char> makeByteBuffer() const;

    /** 保护临时值快照，直到返回的作用域对象销毁。 */
    [[nodiscard]] NativeValueRootScope rootValues(luax::Span<const Value> values);

    /** 构造复合结果，不发布额外返回值，也不暴露 GC 或状态 API。 */
    [[nodiscard]] NativeTemporaryValue makeTemporaryTable();
    [[nodiscard]] NativeTemporaryValue makeTemporaryUserdata(usize size, TypeTag type);
    [[nodiscard]] NativeTemporaryValue rootValue(const Value& value);

    /** 创建驻留的 VM 字符串值，不暴露字符串池。 */
    [[nodiscard]] Value internString(StrView value);

    /** 通过只涉及值的服务读取对象当前生效的元表。 */
    [[nodiscard]] Value metatable(const Value& value) const noexcept;

    /** 解析单个索引值，包括语言正常的元方法路径。 */
    [[nodiscard]] Value index(const Value& object, const Value& key);

    /** 应用语言正常的小于比较语义，不暴露 VM 状态。 */
    [[nodiscard]] bool lessThan(const Value& left, const Value& right);

    /** 当前生效的确定性排序上限。 */
    [[nodiscard]] usize sortElementLimit() const noexcept;
    [[nodiscard]] usize sortComparisonLimit() const noexcept;

    /** 读取或更新已关闭的类型化原生闭包上值，不暴露 VM 栈。 */
    [[nodiscard]] Value upvalue(usize index) const;
    void setUpvalue(usize index, const Value& value);

    /**
     * 遵循 VM 受保护调用合同调用一个值，不暴露栈变化。
     * 未指定 expectedResults 时保留全部结果；显式数量则进行补齐或截断。
     */
    [[nodiscard]] NativeProtectedCallResult protectedCall(const Value& callable, luax::Span<const Value> arguments = {},
                                                          const Value* errorHandler = nullptr,
                                                          Opt<usize> expectedResults = std::nullopt);

    /** 抛出值错误，仅为字符串值添加请求的 Lua 源码位置。 */
    [[noreturn]] void raiseError(const Value& error, LuaInteger level = 1);

    /** 隔离实例拥有的确定性随机流服务，供 strict 数学库使用。 */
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

} // 命名空间 luax::core
