/**
 * @file lapi.cpp
 * @brief Lua 5.1 公共 C API 与运行时桥接的实现
 */

#include "lua.h"
#include "lauxlib.h"
#include "lua_runtime.h"
#include "lualib.h"

#include "common/lua_error.hpp"
#include "common/number_conversion.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/thread.hpp"
#include "core/upvalue.hpp"
#include "core/userdata.hpp"
#include "core/value.hpp"
#include "lib/lib_manager.hpp"
#include "lib/baselib.hpp"
#include "lib/stringlib.hpp"
#include "runtime/runtime_configuration.hpp"
#include "runtime/runtime_services.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm.hpp"
#include "vm/vm_internal.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

static Lua::LuaState* fromCUnchecked(lua_State* L) noexcept {
    return reinterpret_cast<Lua::LuaState*>(L);
}

static Lua::LuaState* fromC(lua_State* L) {
    Lua::LuaState* state = fromCUnchecked(L);
    if (state != nullptr) {
        state->getGlobalState().requireOwnerThread();
    }
    return state;
}

static Lua::LuaState* fromCNoexcept(lua_State* L) noexcept {
    Lua::LuaState* state = fromCUnchecked(L);
    return state != nullptr && state->getGlobalState().isOwnerThread() ? state : nullptr;
}

static lua_State* toC(Lua::LuaState* L) {
    return reinterpret_cast<lua_State*>(L);
}

struct lua_CancellationHandle {
    explicit lua_CancellationHandle(Lua::ExecutionCancellationHandle value) noexcept : value(std::move(value)) {}

    Lua::ExecutionCancellationHandle value;
};

namespace {

void* defaultLuaAllocator(void*, void* pointer, size_t, size_t newSize) {
    if (newSize == 0) {
        std::free(pointer);
        return {};
    }
    return std::realloc(pointer, newSize);
}

void setRuntimeStatus(int* runtimeStatus, int value) noexcept {
    if (runtimeStatus != nullptr) {
        *runtimeStatus = value;
    }
}

Lua::ExecutionPolicy::Clock::time_point deadlineFromTimeout(std::uint64_t timeoutMilliseconds) noexcept {
    using Clock = Lua::ExecutionPolicy::Clock;
    if (timeoutMilliseconds == LUA_RUNTIME_NO_TIMEOUT) {
        return Clock::time_point::max();
    }

    const Clock::time_point now = Clock::now();
    const auto available = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::time_point::max() - now);
    const auto availableCount = available.count();
    if (availableCount < 0 || timeoutMilliseconds > static_cast<std::uint64_t>(availableCount)) {
        return Clock::time_point::max();
    }
    return now + std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(timeoutMilliseconds));
}

int validateRuntimeConfig(const lua_RuntimeConfig* config) noexcept {
    if (config == nullptr) {
        return LUA_RUNTIME_ERR_ARGUMENT;
    }
    if (config->struct_size != sizeof(lua_RuntimeConfig) || config->api_version != LUA_RUNTIME_API_VERSION) {
        return LUA_RUNTIME_ERR_VERSION;
    }
    if ((config->standard_libraries & ~static_cast<std::uint32_t>(LUA_RUNTIME_LIB_ALL)) != 0 ||
        (config->capabilities & ~static_cast<std::uint32_t>(LUA_RUNTIME_CAP_ALL)) != 0) {
        return LUA_RUNTIME_ERR_ARGUMENT;
    }
    if (config->max_stack_slots < static_cast<size_t>(LUA_MINSTACK + 1)) {
        return LUA_RUNTIME_ERR_ARGUMENT;
    }
    return LUA_RUNTIME_OK;
}

int validateExecutionLimits(const lua_RuntimeExecutionLimits* limits) noexcept {
    if (limits == nullptr) {
        return LUA_RUNTIME_ERR_ARGUMENT;
    }
    if (limits->struct_size != sizeof(lua_RuntimeExecutionLimits) || limits->api_version != LUA_RUNTIME_API_VERSION) {
        return LUA_RUNTIME_ERR_VERSION;
    }
    return LUA_RUNTIME_OK;
}

int validateRuntimeMetrics(const lua_RuntimeMetrics* metrics) noexcept {
    if (metrics == nullptr) {
        return LUA_RUNTIME_ERR_ARGUMENT;
    }
    if (metrics->struct_size != sizeof(lua_RuntimeMetrics) || metrics->api_version != LUA_RUNTIME_API_VERSION) {
        return LUA_RUNTIME_ERR_VERSION;
    }
    return LUA_RUNTIME_OK;
}

std::uint32_t publicStopReason(Lua::ExecutionStopReason reason) noexcept {
    switch (reason) {
    case Lua::ExecutionStopReason::None:
        return LUA_RUNTIME_STOP_NONE;
    case Lua::ExecutionStopReason::InstructionBudgetExceeded:
        return LUA_RUNTIME_STOP_INSTRUCTION_BUDGET;
    case Lua::ExecutionStopReason::NativeWorkBudgetExceeded:
        return LUA_RUNTIME_STOP_NATIVE_WORK_BUDGET;
    case Lua::ExecutionStopReason::DeadlineExceeded:
        return LUA_RUNTIME_STOP_DEADLINE;
    case Lua::ExecutionStopReason::Cancelled:
        return LUA_RUNTIME_STOP_CANCELLED;
    }
    return LUA_RUNTIME_STOP_NONE;
}

Lua::RuntimeConfiguration makeRuntimeConfiguration(const lua_RuntimeConfig& config) noexcept {
    Lua::RuntimeConfiguration result;

    result.sandbox.standardLibraries = static_cast<Lua::StandardLibrarySet>(config.standard_libraries);
    result.sandbox.filesystem = (config.capabilities & LUA_RUNTIME_CAP_FILESYSTEM) != 0;
    result.sandbox.process = (config.capabilities & LUA_RUNTIME_CAP_PROCESS) != 0;
    result.sandbox.nativeModules = (config.capabilities & LUA_RUNTIME_CAP_NATIVE_MODULES) != 0;
    result.sandbox.runtimeCompilation = (config.capabilities & LUA_RUNTIME_CAP_RUNTIME_COMPILATION) != 0;
    result.sandbox.binaryChunks = (config.capabilities & LUA_RUNTIME_CAP_BINARY_CHUNKS) != 0;
    result.sandbox.gcControl = (config.capabilities & LUA_RUNTIME_CAP_GC_CONTROL) != 0;

    result.execution.instructionBudget = config.instruction_budget;
    result.execution.nativeWorkBudget = config.native_work_budget;
    result.execution.finalizerBudgetPerDrain = config.finalizer_budget_per_drain;
    result.execution.deadline = deadlineFromTimeout(config.execution_timeout_ms);

    result.resources.maxStringBytes = config.max_string_bytes;
    result.resources.maxOutputBytes = config.max_output_bytes;
    result.resources.maxSourceBytes = config.max_source_bytes;
    result.resources.maxProtoBytes = config.max_proto_bytes;
    result.resources.maxTableArraySlots = config.max_table_array_slots;
    result.resources.maxTableHashEntries = config.max_table_hash_entries;
    result.resources.maxStackSlots = config.max_stack_slots;
    result.resources.maxReturnValues = config.max_return_values;
    result.resources.maxSortElements = config.max_sort_elements;
    result.resources.maxSortComparisons = config.max_sort_comparisons;
    result.resources.maxPatternSteps = config.max_pattern_steps;
    result.resources.maxReaderPieces = config.max_reader_pieces;

    result.compilation.maxSourceBytes = config.max_source_bytes;
    result.compilation.maxReaderPieces = config.max_reader_pieces;
    result.compilation.maxTokens = config.max_compilation_tokens;
    result.compilation.maxAstNodes = config.max_compilation_ast_nodes;
    result.compilation.maxFunctions = config.max_compilation_functions;
    result.compilation.maxConstants = config.max_compilation_constants;
    result.compilation.maxInstructions = config.max_compilation_instructions;
    result.compilation.maxStringBytes = config.max_string_bytes;
    result.compilation.maxNesting = config.max_compilation_nesting;
    result.compilation.deadline.reset();

    return result;
}

Lua::ExecutionPolicy::Limits makeExecutionLimits(const lua_RuntimeExecutionLimits& limits) noexcept {
    Lua::ExecutionPolicy::Limits result;
    result.instructionBudget = limits.instruction_budget;
    result.nativeWorkBudget = limits.native_work_budget;
    result.finalizerBudgetPerDrain = limits.finalizer_budget_per_drain;
    result.deadline = deadlineFromTimeout(limits.timeout_ms);
    return result;
}

enum class ApiIndexKind {
    Stack,
    Registry,
    Globals,
    Environment,
    Upvalue,
    Invalid,
};

struct ApiIndex {
    ApiIndexKind kind = ApiIndexKind::Invalid;
    Lua::usize stackIndex = 0;
    Lua::Function* closure = nullptr;
    Lua::usize upvalueIndex = 0;
};

Lua::usize currentFrameBase(const Lua::LuaState* L) {
    return L->getCurrentCallInfo().base;
}

int apiTop(const Lua::LuaState* L) {
    return static_cast<int>(L->getAbsoluteTop() - currentFrameBase(L));
}

void setApiTop(Lua::LuaState* L, int idx) {
    const Lua::usize base = currentFrameBase(L);
    const Lua::usize oldTop = L->getAbsoluteTop();
    const auto newTop = idx >= 0 ? static_cast<Lua::isize>(base) + idx : static_cast<Lua::isize>(oldTop) + idx + 1;
    if (newTop < static_cast<Lua::isize>(base)) {
        L->error("invalid stack index");
    }

    while (L->getAbsoluteTop() < static_cast<Lua::usize>(newTop)) {
        L->pushNil();
    }
    const Lua::usize resolvedTop = static_cast<Lua::usize>(newTop);
    for (Lua::usize slot = resolvedTop; slot < oldTop; ++slot) {
        L->getStack().at(slot) = Lua::Value();
    }
    L->setAbsoluteTop(resolvedTop);
}

Lua::Function* currentClosure(Lua::LuaState* L) {
    if (L->getCurrentCI() == 0) {
        return {};
    }

    const Lua::usize funcIndex = L->getCurrentCallInfo().func;
    if (funcIndex >= L->getAbsoluteTop()) {
        return {};
    }

    const Lua::Value& value = L->getStack().at(funcIndex);
    return value.isFunction() ? value.asFunction() : nullptr;
}

ApiIndex resolveStackIndex(Lua::LuaState* L, int idx) {
    const Lua::usize base = currentFrameBase(L);
    const Lua::usize top = L->getAbsoluteTop();

    if (idx > 0) {
        const Lua::usize absolute = base + static_cast<Lua::usize>(idx - 1);
        return absolute < top ? ApiIndex{ApiIndexKind::Stack, absolute} : ApiIndex{};
    }

    if (idx < 0 && idx > LUA_REGISTRYINDEX) {
        const auto absolute = static_cast<Lua::isize>(top) + idx;
        return absolute >= static_cast<Lua::isize>(base)
                   ? ApiIndex{ApiIndexKind::Stack, static_cast<Lua::usize>(absolute)}
                   : ApiIndex{};
    }

    if (idx == LUA_REGISTRYINDEX) {
        return ApiIndex{ApiIndexKind::Registry};
    }
    if (idx == LUA_GLOBALSINDEX) {
        return ApiIndex{ApiIndexKind::Globals};
    }
    if (idx == LUA_ENVIRONINDEX) {
        Lua::Function* closure = currentClosure(L);
        return closure != nullptr ? ApiIndex{ApiIndexKind::Environment, 0, closure} : ApiIndex{};
    }
    if (idx < LUA_GLOBALSINDEX) {
        Lua::Function* closure = currentClosure(L);
        const int number = LUA_GLOBALSINDEX - idx;
        if (closure != nullptr && number > 0 && static_cast<Lua::usize>(number) <= closure->getUpvalueCount()) {
            return ApiIndex{ApiIndexKind::Upvalue, 0, closure, static_cast<Lua::usize>(number - 1)};
        }
    }

    return {};
}

std::optional<Lua::Value> readIndex(Lua::LuaState* L, const ApiIndex& index) {
    switch (index.kind) {
    case ApiIndexKind::Stack:
        return L->getStack().at(index.stackIndex);
    case ApiIndexKind::Registry:
        return Lua::Value(L->getGlobalState().getRegistry());
    case ApiIndexKind::Globals:
        return Lua::Value(L->getGlobalTable());
    case ApiIndexKind::Environment:
        return Lua::Value(index.closure->getEnv() != nullptr ? index.closure->getEnv() : L->getGlobalTable());
    case ApiIndexKind::Upvalue: {
        Lua::Upvalue* upvalue = index.closure->getUpvalue(index.upvalueIndex);
        if (upvalue != nullptr) {
            return upvalue->getValue(L->getStack());
        }
        break;
    }
    case ApiIndexKind::Invalid:
        break;
    }
    return std::nullopt;
}

std::optional<Lua::Value> readIndex(Lua::LuaState* L, int idx) {
    return readIndex(L, resolveStackIndex(L, idx));
}

bool writeIndex(Lua::LuaState* L, const ApiIndex& index, const Lua::Value& value) {
    switch (index.kind) {
    case ApiIndexKind::Stack:
        L->getStack().at(index.stackIndex) = value;
        return true;
    case ApiIndexKind::Globals:
        if (value.isTable()) {
            L->setGlobalTable(value.asTable());
            return true;
        }
        return false;
    case ApiIndexKind::Environment:
        if (value.isTable()) {
            index.closure->setEnv(value.asTable());
            return true;
        }
        return false;
    case ApiIndexKind::Upvalue: {
        Lua::Upvalue* upvalue = index.closure->getUpvalue(index.upvalueIndex);
        if (upvalue != nullptr) {
            upvalue->setValue(L->getStack(), value);
            return true;
        }
        return false;
    }
    case ApiIndexKind::Registry:
    case ApiIndexKind::Invalid:
        return false;
    }
    return false;
}

void pushInternalCFunction(Lua::LuaState* state, Lua::CFunction callback) {
    Lua::Function* function = state->getGlobalState().getGC().create<Lua::Function>(callback);
    function->setEnv(state->getGlobalTable());
    state->pushFunction(function);
}

int normalizeLoadResult(lua_State* L, int base, int callStatus, int failureStatus) {
    if (callStatus != LUA_OK) {
        return callStatus;
    }

    const int top = lua_gettop(L);
    if (top == base + 1 && lua_isfunction(L, -1)) {
        return LUA_OK;
    }
    if (top >= base + 2 && lua_isnil(L, base + 1)) {
        lua_remove(L, base + 1);
        lua_settop(L, base + 1);
        return failureStatus;
    }

    lua_settop(L, base);
    lua_pushstring(L, "loader returned an invalid result shape");
    return LUA_ERRRUN;
}

void restoreAbsoluteTopClearingSlots(Lua::LuaState* state, Lua::usize restoredTop) noexcept {
    const Lua::usize oldTop = state->getAbsoluteTop();
    if (restoredTop < oldTop) {
        Lua::Stack& stack = state->getStack();
        const Lua::usize clearEnd = std::min(oldTop, stack.capacity());
        for (Lua::usize slot = restoredTop; slot < clearEnd; ++slot) {
            stack[slot] = Lua::Value();
        }
    }
    state->setAbsoluteTop(restoredTop);
}

lua_State* createPublicThreadTransactional(Lua::LuaState* parent) {
    const Lua::usize savedTop = parent->getAbsoluteTop();
    Lua::Thread* thread = nullptr;
    try {
        thread = Lua::Thread::create(parent);
        parent->pushValue(Lua::Value(thread));
        return toC(thread->getLuaState());
    } catch (...) {
        restoreAbsoluteTopClearingSlots(parent, savedTop);
        if (thread != nullptr) {
            parent->getGlobalState().getGC().destroyManagedObject(thread);
        }
        throw;
    }
}

int publishApiStatusError(Lua::LuaState* state, Lua::usize savedTop, const Lua::Value& errorValue,
                          int status) noexcept {
    const Lua::usize frameBase = currentFrameBase(state);
    const Lua::usize restoredTop = std::max(savedTop, frameBase);
    restoreAbsoluteTopClearingSlots(state, restoredTop);
    if (state->tryPushValueNoAlloc(errorValue)) {
        return status;
    }

    const Lua::Value memoryError(state->getGlobalState().getMemoryErrorMessage());
    if (state->tryPushValueNoAlloc(memoryError)) {
        return LUA_ERRMEM;
    }

    /**
     * @brief 普通 API 压栈会预留一个物理栈槽。
     *
     * 若旧式或内部代码破坏此不变量，应保留调用者前缀，而不能只为发布错误对象就覆盖其末值。
     */
    return LUA_ERRMEM;
}

template <typename Failure>
int publishApiRuntimeException(Lua::LuaState* state, const char* message, Failure& failure) noexcept {
    try {
        Lua::GCString* text = state->getGlobalState().getStringPool().intern(message != nullptr ? message : "");
        return failure(Lua::Value(text), LUA_ERRRUN);
    } catch (...) {
        return failure(Lua::Value(state->getGlobalState().getApiExceptionMessage()), LUA_ERRRUN);
    }
}

template <typename Action, typename Failure>
int apiStatusBoundary(Lua::LuaState* state, Action&& action, Failure&& failure) noexcept {
    static_assert(std::is_nothrow_invocable_r_v<int, Failure&, const Lua::Value&, int>);
    try {
        return std::forward<Action>(action)();
    } catch (const Lua::MemoryError&) {
        return failure(Lua::Value(state->getGlobalState().getMemoryErrorMessage()), LUA_ERRMEM);
    } catch (const std::bad_alloc&) {
        return failure(Lua::Value(state->getGlobalState().getMemoryErrorMessage()), LUA_ERRMEM);
    } catch (const Lua::LuaError& error) {
        if (error.hasErrorObject()) {
            return failure(error.getErrorObject(), LUA_ERRRUN);
        }
        return publishApiRuntimeException(state, error.what(), failure);
    } catch (const std::exception& error) {
        return publishApiRuntimeException(state, error.what(), failure);
    } catch (...) {
        return failure(Lua::Value(state->getGlobalState().getApiExceptionMessage()), LUA_ERRRUN);
    }
}

int valueType(const Lua::Value& value) {
    if (value.isInteger()) {
        return LUA_TNUMBER;
    }
    return static_cast<int>(value.getType());
}

bool rawValueEqual(const Lua::Value& left, const Lua::Value& right) {
    if (left.isString() && right.isString()) {
        return left.asString()->getData() == right.asString()->getData();
    }
    return left == right;
}

const char* upvalueName(const Lua::Function* closure, Lua::usize index) {
    if (closure->isCFunction()) {
        return "";
    }

    Lua::Proto* proto = closure->getProto();
    Lua::GCString* name = proto != nullptr ? proto->getUpvalueName(index) : nullptr;
    return name != nullptr ? name->c_str() : "";
}

Lua::Table* valueMetatable(Lua::LuaState* state, const Lua::Value& value) {
    if (value.isTable()) {
        return value.asTable()->getMetatable();
    }
    if (value.isUserdata()) {
        return value.asUserdata()->getMetatable();
    }
    return state->getGlobalState().getMetatable(value.getType());
}

void setValueMetatable(Lua::LuaState* state, const Lua::Value& value, Lua::Table* metatable) {
    if (value.isTable()) {
        value.asTable()->setMetatable(metatable);
    } else if (value.isUserdata()) {
        value.asUserdata()->setMetatable(metatable);
    } else {
        state->getGlobalState().setMetatable(value.getType(), metatable);
    }
}

int prepareCFunctionCoroutineEntry(lua_State* L, int nargs) {
    Lua::LuaState* state = fromC(L);
    if (state->getCurrentCI() != 0 || apiTop(state) != nargs + 1) {
        return LUA_OK;
    }

    const std::optional<Lua::Value> entry = readIndex(state, 1);
    if (!entry.has_value() || !entry->isFunction() || !entry->asFunction()->isCFunction()) {
        return LUA_OK;
    }

    /**
     * @brief Thread::resume 执行 Lua 调用帧。
     *
     * 轻量可变参数跳板将 C 回调保留在可恢复调用帧内，使普通返回与 C 入口的 lua_yield 均沿用
     * Lua 代码发起 C 调用时的延续路径。其私有环境绑定 `f`，既不改变入口闭包自身环境，也不
     * 限制参数数量。
     */
    static constexpr char source[] = "return f(...)";
    const int status = luaL_loadbuffer(L, source, sizeof(source) - 1, "=(C coroutine entry)");
    if (status == LUA_OK) {
        Lua::Function* trampoline = readIndex(state, -1)->asFunction();
        Lua::GCString* name = state->getGlobalState().getStringPool().intern("f");
        Lua::Table* environment = state->getGlobalState().getGC().create<Lua::Table>();
        trampoline->setEnv(environment);
        environment->set(Lua::Value(name), *entry);
        lua_insert(L, 1);
        lua_remove(L, 2);
    }
    return status;
}

} // namespace

extern "C" {

void lua_runtime_config_init(lua_RuntimeConfig* config) LUA_CXX_NOEXCEPT {
    if (config == nullptr) {
        return;
    }

    const Lua::ResourcePolicy resources;
    const Lua::CompilationPolicy compilation;
    *config = lua_RuntimeConfig{};
    config->struct_size = sizeof(lua_RuntimeConfig);
    config->api_version = LUA_RUNTIME_API_VERSION;
    config->standard_libraries = LUA_RUNTIME_LIB_ALL;
    config->capabilities = LUA_RUNTIME_CAP_ALL;
    config->instruction_budget = LUA_RUNTIME_UNLIMITED;
    config->native_work_budget = LUA_RUNTIME_UNLIMITED;
    config->finalizer_budget_per_drain = LUA_RUNTIME_UNLIMITED;
    config->execution_timeout_ms = LUA_RUNTIME_NO_TIMEOUT;
    config->max_string_bytes = resources.maxStringBytes;
    config->max_output_bytes = resources.maxOutputBytes;
    config->max_source_bytes = resources.maxSourceBytes;
    config->max_proto_bytes = resources.maxProtoBytes;
    config->max_table_array_slots = resources.maxTableArraySlots;
    config->max_table_hash_entries = resources.maxTableHashEntries;
    config->max_stack_slots = resources.maxStackSlots;
    config->max_return_values = resources.maxReturnValues;
    config->max_sort_elements = resources.maxSortElements;
    config->max_sort_comparisons = resources.maxSortComparisons;
    config->max_pattern_steps = resources.maxPatternSteps;
    config->max_reader_pieces = resources.maxReaderPieces;
    config->max_compilation_tokens = compilation.maxTokens;
    config->max_compilation_ast_nodes = compilation.maxAstNodes;
    config->max_compilation_functions = compilation.maxFunctions;
    config->max_compilation_constants = compilation.maxConstants;
    config->max_compilation_instructions = compilation.maxInstructions;
    config->max_compilation_nesting = compilation.maxNesting;
}

void lua_runtime_config_init_gameserver(lua_RuntimeConfig* config) LUA_CXX_NOEXCEPT {
    lua_runtime_config_init(config);
    if (config == nullptr) {
        return;
    }

    constexpr size_t Megabyte = size_t{1024} * 1024U;
    config->standard_libraries = LUA_RUNTIME_LIB_BASE | LUA_RUNTIME_LIB_MATH | LUA_RUNTIME_LIB_STRING |
                                 LUA_RUNTIME_LIB_TABLE | LUA_RUNTIME_LIB_COROUTINE | LUA_RUNTIME_LIB_PACKAGE;
    config->capabilities = 0;
    config->instruction_budget = 10'000'000;
    config->native_work_budget = 64U * Megabyte;
    config->finalizer_budget_per_drain = 1024;
    config->execution_timeout_ms = 5000;
    config->max_string_bytes = 8U * Megabyte;
    config->max_output_bytes = 8U * Megabyte;
    config->max_source_bytes = 8U * Megabyte;
    config->max_proto_bytes = 8U * Megabyte;
    config->max_table_array_slots = 250'000;
    config->max_table_hash_entries = 250'000;
    config->max_stack_slots = 250'000;
    config->max_return_values = 100'000;
    config->max_sort_elements = 250'000;
    config->max_sort_comparisons = 8'000'000;
    config->max_pattern_steps = 4'000'000;
    config->max_reader_pieces = 100'000;
    config->max_compilation_tokens = 250'000;
    config->max_compilation_ast_nodes = 250'000;
    config->max_compilation_functions = 4096;
    config->max_compilation_constants = 250'000;
    config->max_compilation_instructions = 250'000;
    config->max_compilation_nesting = 128;
}

void lua_runtime_execution_limits_init(lua_RuntimeExecutionLimits* limits) LUA_CXX_NOEXCEPT {
    if (limits == nullptr) {
        return;
    }

    *limits = lua_RuntimeExecutionLimits{};
    limits->struct_size = sizeof(lua_RuntimeExecutionLimits);
    limits->api_version = LUA_RUNTIME_API_VERSION;
    limits->instruction_budget = LUA_RUNTIME_UNLIMITED;
    limits->native_work_budget = LUA_RUNTIME_UNLIMITED;
    limits->finalizer_budget_per_drain = LUA_RUNTIME_UNLIMITED;
    limits->timeout_ms = LUA_RUNTIME_NO_TIMEOUT;
}

void lua_runtime_metrics_init(lua_RuntimeMetrics* metrics) LUA_CXX_NOEXCEPT {
    if (metrics == nullptr) {
        return;
    }
    *metrics = lua_RuntimeMetrics{};
    metrics->struct_size = sizeof(lua_RuntimeMetrics);
    metrics->api_version = LUA_RUNTIME_API_VERSION;
}

lua_State* lua_newstate(lua_Alloc allocator, void* userData) LUA_CXX_MAY_THROW {
    lua_Alloc effectiveAllocator = allocator != nullptr ? allocator : defaultLuaAllocator;
    return toC(Lua::LuaState::newAllocatedState(effectiveAllocator, userData));
}

lua_State* lua_newstate_configured(lua_Alloc allocator, void* allocatorUserData, const lua_RuntimeConfig* config,
                                   int* runtimeStatus) LUA_CXX_NOEXCEPT {
    setRuntimeStatus(runtimeStatus, LUA_RUNTIME_OK);
    const int validation = validateRuntimeConfig(config);
    if (validation != LUA_RUNTIME_OK) {
        setRuntimeStatus(runtimeStatus, validation);
        return nullptr;
    }

    try {
        const Lua::RuntimeConfiguration configuration = makeRuntimeConfiguration(*config);
        lua_Alloc effectiveAllocator = allocator != nullptr ? allocator : defaultLuaAllocator;
        Lua::LuaState* state = Lua::LuaState::newAllocatedState(effectiveAllocator, allocatorUserData, &configuration);
        if (state == nullptr) {
            setRuntimeStatus(runtimeStatus, LUA_RUNTIME_ERR_CREATE);
            return nullptr;
        }
        return toC(state);
    } catch (...) {
        setRuntimeStatus(runtimeStatus, LUA_RUNTIME_ERR_CREATE);
        return nullptr;
    }
}

lua_State* luaL_newstate_configured(const lua_RuntimeConfig* config, int* runtimeStatus) LUA_CXX_NOEXCEPT {
    return lua_newstate_configured(nullptr, nullptr, config, runtimeStatus);
}

lua_State* lua_open(void) LUA_CXX_MAY_THROW {
    return lua_newstate(nullptr, nullptr);
}

void lua_close(lua_State* L) LUA_CXX_NOEXCEPT {
    (void)lua_tryclose(L);
}

int lua_tryclose(lua_State* L) LUA_CXX_NOEXCEPT {
    Lua::LuaState* state = fromCUnchecked(L);
    if (state == nullptr) {
        return LUA_OK;
    }
    if (!state->getGlobalState().isOwnerThread()) {
        return LUA_ERRTHREAD;
    }

    Lua::GlobalState& globalState = state->getGlobalState();
    Lua::LuaState* mainState = globalState.getMainThread();
    if (mainState == nullptr) {
        mainState = state;
    }
    if (globalState.getRunningThread() != nullptr || mainState->getCurrentCI() != 0 || state->getCurrentCI() != 0) {
        return LUA_ERRBUSY;
    }

    /**
     * @brief 即使调用者传入协程状态，Lua 5.1 也会关闭整个运行时。
     *
     * 在主状态与原生模块注册表仍存活时运行所有剩余 __gc，再释放根所有者。
     */
    globalState.getGC().finalizeAll(mainState);
    Lua::LuaState::destroyState(mainState);
    return LUA_OK;
}

int lua_runtime_begin_execution(lua_State* L, const lua_RuntimeExecutionLimits* limits) LUA_CXX_NOEXCEPT {
    const int validation = validateExecutionLimits(limits);
    if (validation != LUA_RUNTIME_OK) {
        return validation;
    }

    Lua::LuaState* state = fromCUnchecked(L);
    if (state == nullptr) {
        return LUA_RUNTIME_ERR_ARGUMENT;
    }
    if (!state->getGlobalState().isOwnerThread()) {
        return LUA_RUNTIME_ERR_THREAD;
    }
    if (state->getGlobalState().getRunningThread() != nullptr || state->getCurrentCI() != 0) {
        return LUA_RUNTIME_ERR_BUSY;
    }

    state->getGlobalState().getExecutionPolicy().configure(makeExecutionLimits(*limits));
    return LUA_RUNTIME_OK;
}

int lua_runtime_get_metrics(lua_State* L, lua_RuntimeMetrics* metrics) LUA_CXX_NOEXCEPT {
    const int validation = validateRuntimeMetrics(metrics);
    if (validation != LUA_RUNTIME_OK) {
        return validation;
    }

    Lua::LuaState* state = fromCUnchecked(L);
    if (state == nullptr) {
        return LUA_RUNTIME_ERR_ARGUMENT;
    }
    if (!state->getGlobalState().isOwnerThread()) {
        return LUA_RUNTIME_ERR_THREAD;
    }
    if (state->getGlobalState().getRunningThread() != nullptr || state->getCurrentCI() != 0) {
        return LUA_RUNTIME_ERR_BUSY;
    }

    const Lua::ExecutionPolicy& policy = state->getGlobalState().getExecutionPolicy();
    metrics->initial_instruction_budget = policy.initialInstructionBudget();
    metrics->remaining_instruction_budget = policy.remainingInstructions();
    metrics->consumed_instructions = policy.consumedInstructions();
    metrics->initial_native_work_budget = policy.initialNativeWorkBudget();
    metrics->remaining_native_work_budget = policy.remainingNativeWork();
    metrics->consumed_native_work = policy.consumedNativeWork();
    metrics->finalizer_budget_per_drain = policy.finalizerBudgetPerDrain();
    metrics->deadline_configured = policy.hasDeadline() ? 1U : 0U;
    metrics->cancellation_requested = policy.isCancellationRequested() ? 1U : 0U;
    metrics->last_stop_reason = publicStopReason(policy.lastStopReason());
    return LUA_RUNTIME_OK;
}

lua_CancellationHandle* lua_runtime_get_cancellation_handle(lua_State* L, int* runtimeStatus) LUA_CXX_NOEXCEPT {
    setRuntimeStatus(runtimeStatus, LUA_RUNTIME_OK);
    Lua::LuaState* state = fromCUnchecked(L);
    if (state == nullptr) {
        setRuntimeStatus(runtimeStatus, LUA_RUNTIME_ERR_ARGUMENT);
        return nullptr;
    }
    if (!state->getGlobalState().isOwnerThread()) {
        setRuntimeStatus(runtimeStatus, LUA_RUNTIME_ERR_THREAD);
        return nullptr;
    }

    try {
        lua_CancellationHandle* handle = new (std::nothrow)
            lua_CancellationHandle(state->getGlobalState().getExecutionPolicy().cancellationHandle());
        if (handle == nullptr) {
            setRuntimeStatus(runtimeStatus, LUA_RUNTIME_ERR_MEMORY);
        }
        return handle;
    } catch (...) {
        setRuntimeStatus(runtimeStatus, LUA_RUNTIME_ERR_MEMORY);
        return nullptr;
    }
}

void lua_runtime_request_cancellation(lua_CancellationHandle* handle) LUA_CXX_NOEXCEPT {
    if (handle != nullptr) {
        handle->value.requestCancellation();
    }
}

void lua_runtime_release_cancellation_handle(lua_CancellationHandle* handle) LUA_CXX_NOEXCEPT {
    delete handle;
}

lua_CFunction lua_atpanic(lua_State* L, lua_CFunction panicFunction) LUA_CXX_MAY_THROW {
    return fromC(L)->getGlobalState().setPanicFunction(panicFunction);
}

lua_Alloc lua_getallocf(lua_State* L, void** userData) LUA_CXX_MAY_THROW {
    Lua::LuaAllocator* allocator = fromC(L)->getGlobalState().getAllocator();
    if (userData != nullptr) {
        *userData = allocator != nullptr ? allocator->getUserData() : nullptr;
    }
    return allocator != nullptr ? allocator->getFunction() : nullptr;
}

void lua_setallocf(lua_State* L, lua_Alloc allocatorFunction, void* userData) LUA_CXX_MAY_THROW {
    Lua::LuaAllocator* allocator = fromC(L)->getGlobalState().getAllocator();
    if (allocator != nullptr && allocatorFunction != nullptr) {
        allocator->set(allocatorFunction, userData);
    }
}

int lua_gettop(lua_State* L) LUA_CXX_MAY_THROW {
    return apiTop(fromC(L));
}

void lua_settop(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    setApiTop(fromC(L), idx);
}

int lua_checkstack(lua_State* L, int extra) LUA_CXX_NOEXCEPT {
    Lua::LuaState* state = fromCNoexcept(L);
    if (state == nullptr || extra < 0) {
        return 0;
    }

    const Lua::usize top = state->getAbsoluteTop();
    const Lua::usize additional = static_cast<Lua::usize>(extra);
    /**
     * @brief 预留一个物理栈槽供免分配错误发布，因此普通逻辑栈顶最大为 MAX_STACK_SIZE - 1。
     */
    if (top >= Lua::MAX_STACK_SIZE || additional >= Lua::MAX_STACK_SIZE - top) {
        return 0;
    }

    const Lua::usize desired = top + additional;
    try {
        Lua::Stack& stack = state->getStack();
        const Lua::usize requiredCapacity = desired + 1;
        if (stack.capacity() < requiredCapacity) {
            stack.ensureSpace(requiredCapacity - stack.size());
        }
        state->getCurrentCallInfo().top = std::max(state->getCurrentCallInfo().top, desired);
        return 1;
    } catch (const Lua::MemoryError&) {
        return 0;
    } catch (const std::bad_alloc&) {
        return 0;
    } catch (...) {
        return 0;
    }
}

void lua_checkexecution(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const Lua::ExecutionStopReason reason = state->getGlobalState().getExecutionPolicy().pollStop();
    if (reason != Lua::ExecutionStopReason::None) [[unlikely]] {
        state->setStatus(Lua::ThreadStatus::ErrRun);
        throw Lua::RuntimeError(Lua::Value(state->getGlobalState().getExecutionPolicyErrorMessage(reason)));
    }
}

void lua_xmove(lua_State* from, lua_State* to, int n) LUA_CXX_MAY_THROW {
    if (from == to) {
        return;
    }

    Lua::LuaState* source = fromC(from);
    Lua::LuaState* destination = fromC(to);
    if (n < 0 || n > apiTop(source)) {
        source->error("invalid value count for lua_xmove");
    }
    if (&source->getGlobalState() != &destination->getGlobalState() ||
        source->getGlobalTable() != destination->getGlobalTable()) {
        source->error("cannot move values between independent states");
    }
    if (lua_checkstack(to, n) == 0) {
        destination->error("stack overflow in lua_xmove");
    }

    Lua::Vec<Lua::Value> values;
    values.reserve(static_cast<Lua::usize>(n));
    for (int i = n; i > 0; --i) {
        values.push_back(source->at(-i));
    }
    setApiTop(source, apiTop(source) - n);
    for (const Lua::Value& value : values) {
        destination->pushValue(value);
    }
}

void lua_pushvalue(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto value = readIndex(state, idx);
    if (value.has_value()) {
        state->pushValue(*value);
    }
}

void lua_remove(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const ApiIndex index = resolveStackIndex(state, idx);
    if (index.kind != ApiIndexKind::Stack) {
        return;
    }

    const Lua::usize top = state->getAbsoluteTop();
    for (Lua::usize i = index.stackIndex; i + 1 < top; ++i) {
        state->getStack().at(i) = state->getStack().at(i + 1);
    }
    state->getStack().at(top - 1) = Lua::Value();
    state->setAbsoluteTop(top - 1);
}

void lua_insert(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const ApiIndex index = resolveStackIndex(state, idx);
    const Lua::usize top = state->getAbsoluteTop();
    if (index.kind != ApiIndexKind::Stack || top <= currentFrameBase(state)) {
        return;
    }

    const Lua::Value value = state->getStack().at(top - 1);
    for (Lua::usize i = top - 1; i > index.stackIndex; --i) {
        state->getStack().at(i) = state->getStack().at(i - 1);
    }
    state->getStack().at(index.stackIndex) = value;
}

void lua_replace(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const ApiIndex index = resolveStackIndex(state, idx);
    if (index.kind == ApiIndexKind::Invalid || index.kind == ApiIndexKind::Registry ||
        state->getAbsoluteTop() <= currentFrameBase(state)) {
        return;
    }

    const Lua::Value value = state->pop();
    (void)writeIndex(state, index, value);
}

int lua_type(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    return value.has_value() ? valueType(*value) : LUA_TNONE;
}

const char* lua_typename(lua_State* L, int tp) LUA_CXX_MAY_THROW {
    return fromC(L)->typeName(tp);
}

int lua_isnumber(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto value = readIndex(state, idx);
    if (!value.has_value()) {
        return 0;
    }
    if (value->isNumber()) {
        return 1;
    }
    if (value->isInteger()) {
        return 1;
    }
    if (!value->isString()) {
        return 0;
    }

    state->pushValue(*value);
    const bool result = state->isNumber(-1);
    state->pop();
    return result ? 1 : 0;
}

int lua_isstring(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const int t = lua_type(L, idx);
    return (t == LUA_TSTRING || t == LUA_TNUMBER) ? 1 : 0;
}

int lua_iscfunction(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    return value.has_value() && value->isFunction() && value->asFunction()->isCFunction() ? 1 : 0;
}

int lua_isuserdata(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const int t = lua_type(L, idx);
    return (t == LUA_TUSERDATA || t == LUA_TLIGHTUSERDATA) ? 1 : 0;
}

int lua_equal(lua_State* L, int idx1, int idx2) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto left = readIndex(state, idx1);
    const auto right = readIndex(state, idx2);
    return left.has_value() && right.has_value() && Lua::VM::detail::equal(state, *left, *right) ? 1 : 0;
}

int lua_rawequal(lua_State* L, int idx1, int idx2) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto left = readIndex(state, idx1);
    const auto right = readIndex(state, idx2);
    return left.has_value() && right.has_value() && rawValueEqual(*left, *right) ? 1 : 0;
}

int lua_lessthan(lua_State* L, int idx1, int idx2) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto left = readIndex(state, idx1);
    const auto right = readIndex(state, idx2);
    return left.has_value() && right.has_value() && Lua::VM::detail::lessThan(state, *left, *right) ? 1 : 0;
}

int lua_toboolean(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    return value.has_value() && value->isTrue() ? 1 : 0;
}

lua_Number lua_tonumber(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto value = readIndex(state, idx);
    if (!value.has_value()) {
        return 0;
    }
    if (value->isNumber()) {
        return value->asNumber();
    }
    if (value->isInteger()) {
        return static_cast<lua_Number>(value->asInteger());
    }

    state->pushValue(*value);
    const lua_Number result = state->toNumber(-1);
    state->pop();
    return result;
}

lua_Integer lua_tointeger(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    if (value.has_value() && value->isInteger()) {
        return value->asInteger();
    }
    return static_cast<lua_Integer>(lua_tonumber(L, idx));
}

const char* lua_tolstring(lua_State* L, int idx, size_t* len) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const ApiIndex index = resolveStackIndex(state, idx);
    const auto value = readIndex(state, index);
    if (!value.has_value()) {
        if (len) {
            *len = 0;
        }
        return {};
    }

    /**
     * @brief 读取现有字符串必须保持免分配。
     *
     * 尤其是宿主分配器仍拒绝所有请求时，受保护的加载器失败可能占用预留应急栈槽。
     */
    if (value->isString()) {
        if (len != nullptr) {
            *len = value->asString()->getLength();
        }
        return value->asString()->c_str();
    }

    state->pushValue(*value);
    const char* text = state->toString(-1);
    if (text == nullptr) {
        state->pop();
        if (len) {
            *len = 0;
        }
        return nullptr;
    }
    const Lua::Value converted = state->at(-1);
    if (len) {
        *len = converted.isString() ? converted.asString()->getLength() : std::strlen(text);
    }
    (void)writeIndex(state, index, converted);
    state->pop();
    return text;
}

void* lua_touserdata(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    if (!value.has_value()) {
        return {};
    }
    if (value->isLightUserdata()) {
        return value->asLightUserdata();
    }
    return value->isUserdata() ? value->asUserdata()->getData() : nullptr;
}

lua_CFunction lua_tocfunction(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    if (!value.has_value() || !value->isFunction() || !value->asFunction()->isCFunction()) {
        return nullptr;
    }

    Lua::Function* function = value->asFunction();
    if (function->getApiCFunction() != nullptr) {
        return function->getApiCFunction();
    }
    return reinterpret_cast<lua_CFunction>(function->getCFunction());
}

lua_State* lua_tothread(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    if (!value.has_value() || !value->isThread() || value->asThread() == nullptr) {
        return nullptr;
    }
    return toC(value->asThread()->getLuaState());
}

const void* lua_topointer(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    if (!value.has_value()) {
        return nullptr;
    }
    if (value->isTable()) {
        return value->asTable();
    }
    if (value->isFunction()) {
        return value->asFunction();
    }
    if (value->isThread()) {
        return value->asThread() != nullptr ? value->asThread()->getLuaState() : nullptr;
    }
    if (value->isUserdata()) {
        return value->asUserdata()->getData();
    }
    return value->isLightUserdata() ? value->asLightUserdata() : nullptr;
}

size_t lua_objlen(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    const auto value = readIndex(fromC(L), idx);
    if (!value.has_value()) {
        return 0;
    }
    if (value->isString()) {
        return value->asString()->getLength();
    }
    if (value->isTable()) {
        return value->asTable()->length();
    }
    if (value->isUserdata()) {
        return value->asUserdata()->getDataSize();
    }
    if (value->isNumeric()) {
        size_t length = 0;
        (void)lua_tolstring(L, idx, &length);
        return length;
    }
    return 0;
}

void lua_pushnil(lua_State* L) LUA_CXX_MAY_THROW {
    fromC(L)->pushNil();
}

void lua_pushnumber(lua_State* L, lua_Number n) LUA_CXX_MAY_THROW {
    fromC(L)->pushNumber(n);
}

void lua_pushinteger(lua_State* L, lua_Integer n) LUA_CXX_MAY_THROW {
    fromC(L)->pushNumber(static_cast<Lua::LuaNumber>(n));
}

void lua_pushboolean(lua_State* L, int b) LUA_CXX_MAY_THROW {
    fromC(L)->pushBoolean(b != 0);
}

void lua_pushlstring(lua_State* L, const char* s, size_t len) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    state->pushString(state->getGlobalState().getStringPool().intern(s ? s : "", len));
}

void lua_pushstring(lua_State* L, const char* s) LUA_CXX_MAY_THROW {
    if (s == nullptr) {
        lua_pushnil(L);
        return;
    }
    lua_pushlstring(L, s, std::strlen(s));
}

const char* lua_pushvfstring(lua_State* L, const char* format, va_list arguments) LUA_CXX_MAY_THROW {
    const char* cursor = format != nullptr ? format : "";
    int pieces = 1;
    lua_pushlstring(L, "", 0);

    while (const char* marker = std::strchr(cursor, '%')) {
        lua_pushlstring(L, cursor, static_cast<size_t>(marker - cursor));
        ++pieces;

        const char option = marker[1];
        switch (option) {
        case 's': {
            const char* value = va_arg(arguments, const char*);
            lua_pushstring(L, value != nullptr ? value : "(null)");
            break;
        }
        case 'c': {
            const char value[] = {static_cast<char>(va_arg(arguments, int)), '\0'};
            lua_pushstring(L, value);
            break;
        }
        case 'd':
            lua_pushinteger(L, static_cast<lua_Integer>(va_arg(arguments, int)));
            break;
        case 'f':
            lua_pushnumber(L, static_cast<lua_Number>(va_arg(arguments, double)));
            break;
        case 'p': {
            char buffer[4 * sizeof(void*) + 8]{};
            std::snprintf(buffer, sizeof(buffer), "%p", va_arg(arguments, void*));
            lua_pushstring(L, buffer);
            break;
        }
        case '%':
            lua_pushlstring(L, "%", 1);
            break;
        default: {
            const char literal[] = {'%', option, '\0'};
            lua_pushstring(L, literal);
            break;
        }
        }
        ++pieces;
        cursor = option != '\0' ? marker + 2 : marker + 1;
    }

    lua_pushstring(L, cursor);
    ++pieces;
    lua_concat(L, pieces);
    return lua_tostring(L, -1);
}

const char* lua_pushfstring(lua_State* L, const char* format, ...) LUA_CXX_MAY_THROW {
    va_list arguments;
    va_start(arguments, format);
    try {
        const char* result = lua_pushvfstring(L, format, arguments);
        va_end(arguments);
        return result;
    } catch (...) {
        va_end(arguments);
        throw;
    }
}

void lua_pushcclosure(lua_State* L, lua_CFunction fn, int n) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (fn == nullptr || n < 0 || n > apiTop(state)) {
        state->error("invalid C closure");
    }

    Lua::Vec<Lua::Value> upvalues;
    upvalues.reserve(static_cast<Lua::usize>(n));
    for (int i = n; i > 0; --i) {
        upvalues.push_back(state->at(-i));
    }

    Lua::Function* closure = state->getGlobalState().getGC().create<Lua::Function>(fn);
    closure->setEnv(state->getGlobalTable());
    for (const Lua::Value& value : upvalues) {
        closure->addUpvalue(state->getGlobalState().getGC().create<Lua::Upvalue>(value));
    }
    setApiTop(state, apiTop(state) - n);
    state->pushFunction(closure);
}

void lua_pushlightuserdata(lua_State* L, void* p) LUA_CXX_MAY_THROW {
    fromC(L)->pushValue(Lua::Value(p));
}

int lua_pushthread(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const bool isMainThread = state == state->getGlobalState().getMainThread();
    Lua::Thread* thread = state->getThread();
    if (thread == nullptr) {
        thread = state->getMainThreadFacade();
        if (thread == nullptr) {
            thread = state->getGlobalState().getGC().createRoot<Lua::Thread>(state);
            state->setMainThreadFacade(thread);
        }
    }
    state->pushValue(Lua::Value(thread));
    return isMainThread ? 1 : 0;
}

const char* lua_getupvalue(lua_State* L, int funcindex, int n) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto value = readIndex(state, funcindex);
    if (!value.has_value() || !value->isFunction() || n <= 0) {
        return {};
    }

    Lua::Function* closure = value->asFunction();
    const Lua::usize index = static_cast<Lua::usize>(n - 1);
    Lua::Upvalue* upvalue = closure->getUpvalue(index);
    if (upvalue == nullptr) {
        return {};
    }

    state->pushValue(upvalue->getValue(state->getStack()));
    return upvalueName(closure, index);
}

const char* lua_setupvalue(lua_State* L, int funcindex, int n) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto value = readIndex(state, funcindex);
    if (!value.has_value() || !value->isFunction() || n <= 0) {
        return {};
    }

    Lua::Function* closure = value->asFunction();
    const Lua::usize index = static_cast<Lua::usize>(n - 1);
    Lua::Upvalue* upvalue = closure->getUpvalue(index);
    if (upvalue == nullptr) {
        return {};
    }
    if (apiTop(state) == 0) {
        state->error("lua_setupvalue requires a value");
    }

    const Lua::Value replacement = state->pop();
    upvalue->setValue(state->getStack(), replacement);
    return upvalueName(closure, index);
}

void lua_createtable(lua_State* L, int, int) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    state->pushTable(state->getGlobalState().getGC().create<Lua::Table>());
}

void lua_gettable(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) == 0) {
        state->error("lua_gettable requires a key");
    }
    const auto table = readIndex(state, idx);
    const Lua::Value key = state->at(-1);
    Lua::Value result;
    if (table.has_value()) {
        Lua::VM::detail::gettable(state, *table, key, result);
    }
    state->getStack().at(state->getAbsoluteTop() - 1) = result;
}

void lua_getfield(lua_State* L, int idx, const char* key) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto table = readIndex(state, idx);
    Lua::Value result;
    if (table.has_value()) {
        const Lua::Value fieldKey(state->getGlobalState().getStringPool().intern(key != nullptr ? key : ""));
        Lua::VM::detail::gettable(state, *table, fieldKey, result);
    }
    state->pushValue(result);
}

void lua_rawget(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) == 0) {
        state->error("lua_rawget requires a key");
    }
    const auto table = readIndex(state, idx);
    Lua::Value result;
    if (table.has_value() && table->isTable()) {
        result = table->asTable()->get(state->at(-1));
    }
    state->getStack().at(state->getAbsoluteTop() - 1) = result;
}

void* lua_newuserdata(lua_State* L, size_t size) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    Lua::Userdata* userdata = state->getGlobalState().getGC().create<Lua::Userdata>(static_cast<Lua::usize>(size));
    Lua::Function* closure = currentClosure(state);
    userdata->setEnvironment(closure != nullptr && closure->getEnv() != nullptr ? closure->getEnv()
                                                                                : state->getGlobalTable());
    state->pushUserdata(userdata);
    return userdata->getData();
}

void lua_settable(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) < 2) {
        state->error("lua_settable requires a key and value");
    }
    const Lua::usize savedTop = state->getAbsoluteTop();
    const auto table = readIndex(state, idx);
    const Lua::Value key = state->at(-2);
    const Lua::Value value = state->at(-1);
    if (table.has_value()) {
        Lua::VM::detail::settable(state, *table, key, value);
    }
    restoreAbsoluteTopClearingSlots(state, savedTop - 2);
}

void lua_setfield(lua_State* L, int idx, const char* key) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) == 0) {
        state->error("lua_setfield requires a value");
    }
    const Lua::usize savedTop = state->getAbsoluteTop();
    const auto table = readIndex(state, idx);
    const Lua::Value fieldKey(state->getGlobalState().getStringPool().intern(key != nullptr ? key : ""));
    const Lua::Value value = state->at(-1);
    if (table.has_value()) {
        Lua::VM::detail::settable(state, *table, fieldKey, value);
    }
    restoreAbsoluteTopClearingSlots(state, savedTop - 1);
}

void lua_rawset(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) < 2) {
        state->error("lua_rawset requires a key and value");
    }
    const Lua::usize savedTop = state->getAbsoluteTop();
    const auto table = readIndex(state, idx);
    const Lua::Value key = state->at(-2);
    const Lua::Value value = state->at(-1);
    if (table.has_value() && table->isTable()) {
        table->asTable()->set(key, value);
    }
    restoreAbsoluteTopClearingSlots(state, savedTop - 2);
}

void lua_rawgeti(lua_State* L, int idx, int n) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto table = readIndex(state, idx);
    if (!table.has_value() || !table->isTable()) {
        state->pushNil();
        return;
    }
    state->pushValue(table->asTable()->get(Lua::Value(static_cast<Lua::LuaNumber>(n))));
}

void lua_rawseti(lua_State* L, int idx, int n) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) == 0) {
        state->error("lua_rawseti requires a value");
    }
    const Lua::usize savedTop = state->getAbsoluteTop();
    const auto table = readIndex(state, idx);
    const Lua::Value value = state->at(-1);
    if (table.has_value() && table->isTable()) {
        table->asTable()->set(Lua::Value(static_cast<Lua::LuaNumber>(n)), value);
    }
    restoreAbsoluteTopClearingSlots(state, savedTop - 1);
}

void lua_getglobal(lua_State* L, const char* name) LUA_CXX_MAY_THROW {
    lua_getfield(L, LUA_GLOBALSINDEX, name);
}

void lua_setglobal(lua_State* L, const char* name) LUA_CXX_MAY_THROW {
    lua_setfield(L, LUA_GLOBALSINDEX, name);
}

int lua_getmetatable(lua_State* L, int objindex) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto value = readIndex(state, objindex);
    if (!value.has_value()) {
        return 0;
    }

    Lua::Table* metatable = valueMetatable(state, *value);
    if (metatable == nullptr) {
        return 0;
    }
    state->pushTable(metatable);
    return 1;
}

int lua_setmetatable(lua_State* L, int objindex) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto value = readIndex(state, objindex);
    if (!value.has_value() || apiTop(state) == 0) {
        return 0;
    }

    const Lua::Value candidate = state->at(-1);
    if (!candidate.isNil() && !candidate.isTable()) {
        state->error("table or nil expected for metatable");
    }
    Lua::Table* metatable = candidate.isTable() ? candidate.asTable() : nullptr;
    setValueMetatable(state, *value, metatable);
    state->pop();
    return 1;
}

void lua_getfenv(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    const auto value = readIndex(state, idx);
    Lua::Table* environment = nullptr;

    if (value.has_value() && value->isFunction()) {
        environment = value->asFunction()->getEnv();
    } else if (value.has_value() && value->isUserdata()) {
        environment = value->asUserdata()->getEnvironment();
    } else if (value.has_value() && value->isThread() && value->asThread() != nullptr) {
        environment = value->asThread()->getLuaState()->getGlobalTable();
    }

    if (environment != nullptr) {
        state->pushTable(environment);
    } else {
        state->pushNil();
    }
}

int lua_setfenv(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) == 0 || !state->at(-1).isTable()) {
        state->error("lua_setfenv requires an environment table");
    }

    const auto value = readIndex(state, idx);
    Lua::Table* environment = state->at(-1).asTable();
    int changed = 0;
    if (value.has_value() && value->isFunction()) {
        value->asFunction()->setEnv(environment);
        changed = 1;
    } else if (value.has_value() && value->isUserdata()) {
        value->asUserdata()->setEnvironment(environment);
        changed = 1;
    } else if (value.has_value() && value->isThread() && value->asThread() != nullptr) {
        value->asThread()->getLuaState()->setGlobalTable(environment);
        changed = 1;
    }
    state->pop();
    return changed;
}

void lua_call(lua_State* L, int nargs, int nresults) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    Lua::RuntimeServices services(state->getGlobalState());
    Lua::VM::call(services, state, nargs, nresults);
}

int lua_pcall(lua_State* L, int nargs, int nresults, int errfunc) LUA_CXX_NOEXCEPT {
    Lua::LuaState* state = fromCNoexcept(L);
    if (state == nullptr) {
        return LUA_ERRRUN;
    }
    const Lua::usize frameBase = currentFrameBase(state);
    const Lua::usize absoluteTop = state->getAbsoluteTop();
    const Lua::usize argumentCount = nargs >= 0 ? static_cast<Lua::usize>(nargs) : 0;
    const Lua::usize savedPrefixTop =
        nargs >= 0 && absoluteTop >= frameBase + argumentCount + 1 ? absoluteTop - argumentCount - 1 : frameBase;

    auto failure = [state, savedPrefixTop](const Lua::Value& errorValue, int status) noexcept {
        const int result = publishApiStatusError(state, savedPrefixTop, errorValue, status);
        state->setStatus(Lua::ThreadStatus::OK);
        return result;
    };
    return apiStatusBoundary(
        state,
        [&]() {
            int internalErrorFunction = errfunc;
            if (errfunc > 0 && state->getCurrentCI() == 0) {
                internalErrorFunction += static_cast<int>(currentFrameBase(state));
            }
            return state->pcall(nargs, nresults, internalErrorFunction);
        },
        failure);
}

int lua_cpcall(lua_State* L, lua_CFunction function, void* userData) LUA_CXX_NOEXCEPT {
    Lua::LuaState* state = fromCNoexcept(L);
    if (state == nullptr) {
        return LUA_ERRRUN;
    }
    const Lua::usize savedTop = state->getAbsoluteTop();
    auto failure = [state, savedTop](const Lua::Value& errorValue, int status) noexcept {
        const int result = publishApiStatusError(state, savedTop, errorValue, status);
        state->setStatus(Lua::ThreadStatus::OK);
        return result;
    };
    return apiStatusBoundary(
        state,
        [&]() {
            lua_pushcclosure(L, function, 0);
            lua_pushlightuserdata(L, userData);
            return lua_pcall(L, 1, 0, 0);
        },
        failure);
}

lua_State* lua_newthread(lua_State* L) LUA_CXX_MAY_THROW {
    return createPublicThreadTransactional(fromC(L));
}

lua_State* lua_trynewthread(lua_State* L) LUA_CXX_NOEXCEPT {
    if (fromCNoexcept(L) == nullptr) {
        return nullptr;
    }
    try {
        return createPublicThreadTransactional(fromC(L));
    } catch (...) {
        return nullptr;
    }
}

int lua_resume(lua_State* L, int nargs) LUA_CXX_NOEXCEPT {
    Lua::LuaState* state = fromCNoexcept(L);
    if (state == nullptr) {
        return LUA_ERRRUN;
    }
    Lua::Thread* thread = state->getThread();

    auto fail = [&](const Lua::Value& errorValue, int status) noexcept {
        /**
         * @brief 强回滚可能移除暂停调用帧，应在回滚后重新计算基址，避免发布到陈旧基址上方。
         */
        const int result = publishApiStatusError(state, currentFrameBase(state), errorValue, status);
        state->setStatus(static_cast<Lua::ThreadStatus>(result));
        return result;
    };
    auto runtimeError = [&](const char* message) noexcept { return publishApiRuntimeException(state, message, fail); };

    if (thread == nullptr) {
        return runtimeError("cannot resume main state");
    }
    if (nargs < 0 || nargs > apiTop(state)) {
        return runtimeError("invalid resume argument count");
    }

    Lua::GlobalState& globalState = state->getGlobalState();
    Lua::LuaState* bridge = globalState.getMainThread();
    Lua::Thread* running = globalState.getRunningThread();
    if (running != nullptr && running != thread) {
        bridge = running->getLuaState();
    }
    if (bridge == nullptr || bridge == state) {
        return runtimeError("cannot find resume caller state");
    }

    const Lua::usize bridgeTop = bridge->getAbsoluteTop();
    auto failure = [&](const Lua::Value& errorValue, int status) noexcept {
        restoreAbsoluteTopClearingSlots(bridge, bridgeTop);
        thread->abortResume(status == LUA_ERRMEM ? Lua::ThreadStatus::ErrMem : Lua::ThreadStatus::ErrRun);
        return fail(errorValue, status);
    };
    return apiStatusBoundary(
        state,
        [&]() {
            const int preparationStatus = prepareCFunctionCoroutineEntry(L, nargs);
            if (preparationStatus != LUA_OK) {
                const Lua::Value errorValue = state->at(-1);
                thread->abortResume(preparationStatus == LUA_ERRMEM ? Lua::ThreadStatus::ErrMem
                                                                    : Lua::ThreadStatus::ErrRun);
                return fail(errorValue, preparationStatus);
            }
            const int stateTop = apiTop(state);
            /**
             * @brief Thread::resume 负责 VM 状态转换，并要求恢复参数位于调用者栈上。
             *
             * 保持桥接层已有前缀不变。
             */
            for (int i = nargs; i > 0; --i) {
                bridge->pushValue(state->at(-i));
            }
            setApiTop(state, stateTop - nargs);

            const bool resumed = thread->resume(bridge, nargs);
            const Lua::usize outputTop = bridge->getAbsoluteTop();
            const Lua::usize outputCount = outputTop >= bridgeTop ? outputTop - bridgeTop : 0;
            if (!resumed) {
                Lua::Value errorValue;
                if (outputCount >= 2) {
                    errorValue = bridge->getStack().at(bridgeTop + 1);
                }
                restoreAbsoluteTopClearingSlots(bridge, bridgeTop);

                int status = static_cast<int>(state->getStatus());
                if (status == LUA_OK || status == LUA_YIELD) {
                    status = LUA_ERRRUN;
                }
                if (outputCount < 2) {
                    auto& pool = globalState.getStringPool();
                    errorValue = Lua::Value(pool.intern("coroutine resume failed"));
                }
                return fail(errorValue, status);
            }

            Lua::LuaVector<Lua::Value> outputValues(Lua::LuaStdAllocator<Lua::Value>(globalState.getAllocator()));
            if (outputCount > 1) {
                outputValues.reserve(outputCount - 1);
                for (Lua::usize i = 1; i < outputCount; ++i) {
                    outputValues.push_back(bridge->getStack().at(bridgeTop + i));
                }
            }
            restoreAbsoluteTopClearingSlots(bridge, bridgeTop);

            if (thread->isSuspended()) {
                setApiTop(state, 0);
                for (const Lua::Value& value : outputValues) {
                    state->pushValue(value);
                }
                return static_cast<int>(LUA_YIELD);
            }

            /**
             * @brief 内部协程运行器将结果复制给调用者；公开 lua_resume 还必须将结果留在被恢复状态
             * 自身的 API 栈上。
             */
            setApiTop(state, 0);
            for (const Lua::Value& value : outputValues) {
                state->pushValue(value);
            }
            return static_cast<int>(LUA_OK);
        },
        failure);
}

int lua_error(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) == 0) {
        state->error("lua_error requires an error object");
    }
    return state->error();
}

int lua_next(lua_State* L, int idx) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (apiTop(state) == 0) {
        state->error("lua_next requires a key");
    }

    const auto table = readIndex(state, idx);
    if (!table.has_value() || !table->isTable()) {
        state->error("lua_next expects a table");
    }

    const Lua::usize keySlot = state->getAbsoluteTop() - 1;
    Lua::Value nextKey;
    Lua::Value nextValue;
    if (!table->asTable()->next(state->getStack().at(keySlot), nextKey, nextValue)) {
        restoreAbsoluteTopClearingSlots(state, keySlot);
        return 0;
    }

    state->pushValue(nextValue);
    state->getStack().at(keySlot) = nextKey;
    return 1;
}

void lua_concat(lua_State* L, int n) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (n < 0 || n > apiTop(state)) {
        state->error("invalid concat operand count");
    }
    if (n == 0) {
        lua_pushlstring(L, "", 0);
        return;
    }
    if (n == 1) {
        return;
    }

    const Lua::usize first = state->getAbsoluteTop() - static_cast<Lua::usize>(n);
    Lua::RuntimeServices services(state->getGlobalState());
    Lua::VM::detail::concat(services, state, &state->getStack()[first], 0, 0, n - 1);
    restoreAbsoluteTopClearingSlots(state, first + 1);
}

int lua_yield(lua_State* L, int nresults) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    if (nresults < 0 || nresults > apiTop(state)) {
        state->error("invalid yield result count");
    }
    if (!state->canYield()) {
        state->error("cannot yield across non-resumable call boundaries");
    }

    state->setStatus(Lua::ThreadStatus::Yield);
    state->setYieldResults(nresults);
    return 0;
}

int lua_status(lua_State* L) LUA_CXX_MAY_THROW {
    return static_cast<int>(fromC(L)->getStatus());
}

int lua_gc(lua_State* L, int what, int data) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    Lua::GarbageCollector& gc = state->getGlobalState().getGC();
    switch (what) {
    case LUA_GCSTOP:
        gc.stopAutomatic();
        return 0;
    case LUA_GCRESTART:
        gc.restartAutomatic();
        return 0;
    case LUA_GCCOLLECT:
        (void)gc.collect(state);
        gc.restartAutomatic();
        return 0;
    case LUA_GCCOUNT:
        return static_cast<int>(gc.getTotalMemory() >> 10U);
    case LUA_GCCOUNTB:
        return static_cast<int>(gc.getTotalMemory() & 0x3ffU);
    case LUA_GCSTEP:
        return gc.step(state, data) ? 1 : 0;
    case LUA_GCSETPAUSE:
        return gc.setPause(data);
    case LUA_GCSETSTEPMUL:
        return gc.setStepMultiplier(data);
    default:
        return -1;
    }
}

int luaL_loadbuffer(lua_State* L, const char* buffer, size_t size, const char* name) LUA_CXX_NOEXCEPT {
    if (L == nullptr || (buffer == nullptr && size != 0)) {
        return LUA_ERRSYNTAX;
    }

    Lua::LuaState* state = fromCNoexcept(L);
    if (state == nullptr) {
        return LUA_ERRRUN;
    }
    const int base = apiTop(state);
    const Lua::usize savedTop = state->getAbsoluteTop();
    auto failure = [state, savedTop](const Lua::Value& errorValue, int status) noexcept {
        return publishApiStatusError(state, savedTop, errorValue, status);
    };
    return apiStatusBoundary(
        state,
        [&]() {
            pushInternalCFunction(state, Lua::luaB_loadstringTrusted);
            lua_pushlstring(L, buffer != nullptr ? buffer : "", size);
            lua_pushstring(L, name != nullptr ? name : "=(loadbuffer)");
            return normalizeLoadResult(L, base, lua_pcall(L, 2, LUA_MULTRET, 0), LUA_ERRSYNTAX);
        },
        failure);
}

int luaL_loadstring(lua_State* L, const char* source) LUA_CXX_NOEXCEPT {
    return luaL_loadbuffer(L, source != nullptr ? source : "", source != nullptr ? std::strlen(source) : 0,
                           source != nullptr ? source : "");
}

int luaL_loadfile(lua_State* L, const char* filename) LUA_CXX_NOEXCEPT {
    if (L == nullptr) {
        return LUA_ERRFILE;
    }

    Lua::LuaState* state = fromCNoexcept(L);
    if (state == nullptr) {
        return LUA_ERRRUN;
    }
    const int base = apiTop(state);
    const Lua::usize savedTop = state->getAbsoluteTop();
    auto failure = [state, savedTop](const Lua::Value& errorValue, int status) noexcept {
        return publishApiStatusError(state, savedTop, errorValue, status);
    };
    return apiStatusBoundary(
        state,
        [&]() {
            pushInternalCFunction(state, Lua::luaB_loadfileTrusted);
            if (filename == nullptr) {
                lua_pushnil(L);
            } else {
                lua_pushstring(L, filename);
            }
            const int callStatus = lua_pcall(L, 1, LUA_MULTRET, 0);
            int failureStatus = LUA_ERRSYNTAX;
            if (callStatus == LUA_OK && lua_gettop(L) >= base + 2 && lua_isnil(L, base + 1)) {
                const char* message = lua_tostring(L, base + 2);
                if (message != nullptr && (std::strstr(message, "cannot open") != nullptr ||
                                           std::strstr(message, "cannot read") != nullptr)) {
                    failureStatus = LUA_ERRFILE;
                }
            }
            return normalizeLoadResult(L, base, callStatus, failureStatus);
        },
        failure);
}

int lua_load(lua_State* L, lua_Reader reader, void* data, const char* chunkname) LUA_CXX_NOEXCEPT {
    if (L == nullptr || reader == nullptr) {
        return LUA_ERRSYNTAX;
    }

    Lua::LuaState* state = fromCNoexcept(L);
    if (state == nullptr) {
        return LUA_ERRRUN;
    }
    const Lua::usize savedTop = state->getAbsoluteTop();
    auto failure = [state, savedTop](const Lua::Value& errorValue, int status) noexcept {
        return publishApiStatusError(state, savedTop, errorValue, status);
    };
    return apiStatusBoundary(
        state,
        [&]() {
            Lua::LuaString source{Lua::LuaStdAllocator<char>(state->getGlobalState().getAllocator())};
            for (;;) {
                size_t size = 0;
                const char* piece = reader(L, data, &size);
                if (piece == nullptr || size == 0) {
                    break;
                }
                source.append(piece, size);
            }
            return luaL_loadbuffer(L, source.data(), source.size(), chunkname != nullptr ? chunkname : "=(load)");
        },
        failure);
}

int lua_dump(lua_State* L, lua_Writer writer, void* data) LUA_CXX_NOEXCEPT {
    if (L == nullptr || writer == nullptr) {
        return 1;
    }

    Lua::LuaState* state = fromCNoexcept(L);
    if (state == nullptr || !lua_isfunction(L, -1) || lua_iscfunction(L, -1)) {
        return 1;
    }

    const int base = apiTop(state);
    const Lua::usize savedTop = state->getAbsoluteTop();
    auto failure = [state, savedTop](const Lua::Value&, int status) noexcept {
        restoreAbsoluteTopClearingSlots(state, savedTop);
        return status == LUA_ERRMEM ? LUA_ERRMEM : 1;
    };
    return apiStatusBoundary(
        state,
        [&]() {
            pushInternalCFunction(state, Lua::str_dump);
            lua_pushvalue(L, base);
            const int status = lua_pcall(L, 1, 1, 0);
            if (status != LUA_OK) {
                lua_settop(L, base);
                return status;
            }

            size_t size = 0;
            const char* bytes = lua_tolstring(L, -1, &size);
            const int writerStatus = bytes != nullptr ? writer(L, bytes, size, data) : 1;
            lua_settop(L, base);
            return writerStatus;
        },
        failure);
}

void lua_setlevel(lua_State* from, lua_State* to) LUA_CXX_MAY_THROW {
    fromC(to)->setHostCallDepth(fromC(from)->getHostCallDepth());
}

int luaL_ref(lua_State* L, int tableIndex) LUA_CXX_MAY_THROW {
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return LUA_REFNIL;
    }

    const int absoluteTable =
        tableIndex < 0 && tableIndex > LUA_REGISTRYINDEX ? lua_gettop(L) + tableIndex + 1 : tableIndex;
    lua_rawgeti(L, absoluteTable, 0);
    const auto convertedReference = Lua::checkedLuaInteger(lua_tonumber(L, -1), Lua::IntegerConversion::Exact);
    int reference = convertedReference.has_value() && *convertedReference > 0 ? *convertedReference : 0;
    lua_pop(L, 1);

    if (reference != 0) {
        lua_rawgeti(L, absoluteTable, reference);
        lua_rawseti(L, absoluteTable, 0);
    } else {
        const size_t length = lua_objlen(L, absoluteTable);
        if (length >= static_cast<size_t>(std::numeric_limits<int>::max())) {
            return luaL_error(L, "reference table is too large");
        }
        reference = static_cast<int>(length) + 1;
    }
    lua_rawseti(L, absoluteTable, reference);
    return reference;
}

void luaL_unref(lua_State* L, int tableIndex, int reference) LUA_CXX_MAY_THROW {
    if (reference < 0) {
        return;
    }

    const int absoluteTable =
        tableIndex < 0 && tableIndex > LUA_REGISTRYINDEX ? lua_gettop(L) + tableIndex + 1 : tableIndex;
    lua_rawgeti(L, absoluteTable, 0);
    lua_rawseti(L, absoluteTable, reference);
    lua_pushinteger(L, reference);
    lua_rawseti(L, absoluteTable, 0);
}

int luaopen_base(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = fromC(L);
    state->requireStandardLibrary("base");
    state->requireStandardLibrary(LUA_COLIBNAME);
    Lua::StandardLibrary::openCatalogLibrary(state, "base");
    Lua::StandardLibrary::openCatalogLibrary(state, LUA_COLIBNAME);
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    lua_getglobal(L, LUA_COLIBNAME);
    return 2;
}

int luaopen_table(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::StandardLibrary::openCatalogLibrary(fromC(L), LUA_TABLIBNAME);
    lua_getglobal(L, LUA_TABLIBNAME);
    return 1;
}

int luaopen_io(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::StandardLibrary::openCatalogLibrary(fromC(L), LUA_IOLIBNAME);
    lua_getglobal(L, LUA_IOLIBNAME);
    return 1;
}

int luaopen_os(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::StandardLibrary::openCatalogLibrary(fromC(L), LUA_OSLIBNAME);
    lua_getglobal(L, LUA_OSLIBNAME);
    return 1;
}

int luaopen_string(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::StandardLibrary::openCatalogLibrary(fromC(L), LUA_STRLIBNAME);
    lua_getglobal(L, LUA_STRLIBNAME);
    return 1;
}

int luaopen_math(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::StandardLibrary::openCatalogLibrary(fromC(L), LUA_MATHLIBNAME);
    lua_getglobal(L, LUA_MATHLIBNAME);
    return 1;
}

int luaopen_debug(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::StandardLibrary::openCatalogLibrary(fromC(L), LUA_DBLIBNAME);
    lua_getglobal(L, LUA_DBLIBNAME);
    return 1;
}

int luaopen_package(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::StandardLibrary::openCatalogLibrary(fromC(L), LUA_LOADLIBNAME);
    lua_getglobal(L, LUA_LOADLIBNAME);
    return 1;
}

void luaL_openlibs(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::StandardLibrary::openAll(fromC(L));
}
}
