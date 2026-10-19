/**
 * @file vm_call.cpp
 * @brief VM 调用、返回、C 调用与尾调用辅助函数
 */

#include "vm/vm_internal.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/buffer.hpp"
#include "core/host_object_handle.hpp"
#include "core/metatable.hpp"
#include "core/table.hpp"
#include "core/value.hpp"
#include "luax/host_error.hpp"
#include "luax/host_internal.hpp"
#include "stdlib/native_call.hpp"
#include "vm/state/call_info.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/state/stack.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <string>

namespace luax::core::VM::detail {

namespace {

luax::CharPtr luaTypeName(const Value& value) {
    switch (value.getType()) {
    case ValueType::Nil:
        return "nil";
    case ValueType::Boolean:
        return "boolean";
    case ValueType::LightUserdata:
        return "userdata";
    case ValueType::Number:
        return "number";
    case ValueType::Integer:
        return "integer";
    case ValueType::TaggedScalar:
        return "tagged_scalar";
    case ValueType::String:
        return "string";
    case ValueType::Table:
        return "table";
    case ValueType::Function:
        return "function";
    case ValueType::Userdata:
        return "userdata";
    case ValueType::Thread:
        return "thread";
    }
    return "value";
}

OwnedStr formatCallTypeError(const Value& value, const OwnedStr& callTargetName) {
    luax::CharPtr typeName = luaTypeName(value);
    if (!callTargetName.empty()) {
        return OwnedStr("attempt to call ") + callTargetName + " (a " + typeName + " value)";
    }
    return OwnedStr("attempt to call a ") + typeName + " value";
}

[[nodiscard]] luax::Str boundedHostText(luax::StrView value, usize limit) {
    return luax::Str(value.substr(0, std::min(value.size(), limit)));
}

[[nodiscard]] luax::Error hostBoundaryError(luax::ErrorCode code, luax::Str message,
                                            luax::StopReason reason = luax::StopReason::none) {
    return luax::Error(code, luax::ErrorPhase::execution, std::move(message), reason);
}

[[nodiscard]] luax::Error boundedHostError(const luax::Error& error, usize limit) {
    luax::Opt<luax::SourceLocation> location = error.location();
    if (location) {
        location->source = boundedHostText(location->source, limit);
    }
    return luax::Error(error.code(), error.phase(), boundedHostText(error.message(), limit), error.stopReason(),
                       boundedHostText(error.module(), limit), std::move(location), error.cause(), error.budget());
}

[[nodiscard]] luax::HostValueMeasure measureLuaHostValue(const Value& value) noexcept {
    if (value.isNil()) {
        return luax::measureHostValue(luax::ValueKind::nil);
    }
    if (value.isBoolean()) {
        return luax::measureHostValue(luax::ValueKind::boolean);
    }
    if (value.isNumber()) {
        return luax::measureHostValue(luax::ValueKind::number);
    }
    if (value.isInteger()) {
        return luax::measureHostValue(luax::ValueKind::integer);
    }
    if (value.isTaggedScalar()) {
        return luax::measureHostValue(luax::ValueKind::tagged_scalar);
    }
    if (value.isString() && value.asString() != nullptr) {
        return luax::measureHostValue(luax::ValueKind::string,
                                      static_cast<luax::u64>(value.asString()->view().size()));
    }
    if (value.isUserdata() && isBuffer(value.asUserdata())) {
        return luax::measureHostValue(luax::ValueKind::buffer,
                                      static_cast<luax::u64>(luax::core::bufferBytes(*value.asUserdata()).size()));
    }
    if (value.isUserdata() && isHostObjectHandle(value.asUserdata())) {
        return luax::measureHostValue(luax::ValueKind::object_handle);
    }
    return {0, 0};
}

void chargeHostCrossing(luax::detail::HostCallMeter& meter, luax::HostResourceKind primary,
                        luax::HostValueMeasure measure) {
    if (auto status = meter.charge(primary, measure.valueBytes); !status) {
        throw HostCallError(std::move(status).error());
    }
    if (auto status = meter.charge(luax::HostResourceKind::copy_bytes, measure.payloadBytes); !status) {
        throw HostCallError(std::move(status).error());
    }
    if (auto status = meter.charge(luax::HostResourceKind::conversion_bytes, measure.valueBytes); !status) {
        throw HostCallError(std::move(status).error());
    }
}

void chargeHostDiagnostic(luax::detail::HostCallMeter& meter, const luax::Error& error, usize limit) {
    luax::u64 bytes = static_cast<luax::u64>(std::min(error.message().size(), limit));
    bytes += static_cast<luax::u64>(std::min(error.module().size(), limit));
    if (error.location()) {
        bytes += static_cast<luax::u64>(std::min(error.location()->source.size(), limit));
    }
    if (auto status = meter.charge(luax::HostResourceKind::diagnostic_bytes, bytes); !status) {
        throw HostCallError(std::move(status).error());
    }
}

[[nodiscard]] luax::OwnedValue detachHostArgument(const Value& value, usize& stringBytes, usize& bufferByteCount,
                                                  const luax::detail::HostFunctionLimits& limits) {
    if (value.isNil()) {
        return luax::OwnedValue::nil();
    }
    if (value.isBoolean()) {
        return luax::OwnedValue::boolean(value.asBoolean());
    }
    if (value.isNumber()) {
        return luax::OwnedValue::number(value.asNumber());
    }
    if (value.isInteger()) {
        return luax::OwnedValue::integer(value.asInteger());
    }
    if (value.isTaggedScalar()) {
        const TaggedScalar tagged = value.asTaggedScalar();
        return luax::OwnedValue::taggedScalar(luax::TypeTag{tagged.type.id, tagged.type.version}, tagged.bits);
    }
    if (value.isString() && value.asString() != nullptr) {
        const StrView text = value.asString()->view();
        if (text.size() > limits.maxArgumentStringBytes - stringBytes) {
            throw HostCallError(hostBoundaryError(luax::ErrorCode::resource_limit,
                                                  "Host function argument string budget exceeded",
                                                  luax::StopReason::memory_limit));
        }
        stringBytes += text.size();
        return luax::OwnedValue::string(luax::Str(text));
    }
    if (value.isUserdata() && isBuffer(value.asUserdata())) {
        const luax::Span<const std::byte> bytes = luax::core::bufferBytes(*value.asUserdata());
        if (bytes.size() > limits.maxArgumentBufferBytes - bufferByteCount) {
            throw HostCallError(hostBoundaryError(luax::ErrorCode::resource_limit,
                                                  "Host function argument buffer budget exceeded",
                                                  luax::StopReason::memory_limit));
        }
        bufferByteCount += bytes.size();
        return luax::OwnedValue::buffer(luax::Buffer(bytes.begin(), bytes.end()));
    }
    if (value.isUserdata()) {
        if (const luax::ObjectHandle* handle = hostObjectHandle(value.asUserdata())) {
            if (!handle->structurallyValid()) {
                throw HostCallError(hostBoundaryError(luax::ErrorCode::stale_handle,
                                                      "Host object argument is structurally stale"));
            }
            return luax::OwnedValue::objectHandle(*handle);
        }
    }
    throw HostCallError(
        hostBoundaryError(luax::ErrorCode::unsupported_value,
                          luax::Str("Host function cannot receive a script ") + luaTypeName(value) + " value"));
}

void pushHostResult(LuaState* state, luax::HostFunction& function, const luax::OwnedValue& value, usize& stringBytes,
                    usize& bufferBytes, const luax::detail::HostFunctionLimits& limits) {
    switch (value.kind()) {
    case luax::ValueKind::nil:
        state->pushValue(Value());
        return;
    case luax::ValueKind::boolean:
        state->pushBoolean(*value.booleanIf());
        return;
    case luax::ValueKind::number:
        state->pushNumber(*value.numberIf());
        return;
    case luax::ValueKind::integer:
        state->pushValue(Value(static_cast<LuaInteger>(*value.integerIf())));
        return;
    case luax::ValueKind::tagged_scalar: {
        const luax::TaggedScalar& tagged = *value.taggedScalarIf();
        if (!luax::detail::HostFunctionAccess::acceptsTaggedScalar(function, tagged.type, tagged.bits)) {
            throw HostCallError(
                hostBoundaryError(luax::ErrorCode::unsupported_value,
                                  "Host function returned an unregistered or out-of-width TaggedScalar"));
        }
        state->pushValue(Value(TaggedScalar{TypeTag{tagged.type.id, tagged.type.version}, tagged.bits}));
        return;
    }
    case luax::ValueKind::string: {
        const luax::Str& text = *value.stringIf();
        if (text.size() > limits.maxResultStringBytes - stringBytes) {
            throw HostCallError(hostBoundaryError(luax::ErrorCode::resource_limit,
                                                  "Host function result string budget exceeded",
                                                  luax::StopReason::memory_limit));
        }
        stringBytes += text.size();
        state->pushString(state->getGlobalState().getStringPool().intern(text));
        return;
    }
    case luax::ValueKind::buffer: {
        const luax::Buffer& bytes = *value.bufferIf();
        if (bytes.size() > limits.maxResultBufferBytes - bufferBytes) {
            throw HostCallError(hostBoundaryError(luax::ErrorCode::resource_limit,
                                                  "Host function result buffer budget exceeded",
                                                  luax::StopReason::memory_limit));
        }
        bufferBytes += bytes.size();
        GarbageCollector& gc = state->getGlobalState().getGC();
        Userdata* buffer = gc.createRoot<Userdata>(bytes.size());
        try {
            initializeBuffer(*buffer);
            if (!bytes.empty()) {
                std::memcpy(buffer->getData(), bytes.data(), bytes.size());
            }
            state->pushValue(Value(buffer));
        } catch (...) {
            gc.removeRoot(buffer);
            gc.destroyManagedObject(buffer);
            throw;
        }
        gc.removeRoot(buffer);
        return;
    }
    case luax::ValueKind::object_handle: {
        const luax::ObjectHandle& handle = *value.objectHandleIf();
        if (!handle.structurallyValid()) {
            throw HostCallError(hostBoundaryError(luax::ErrorCode::stale_handle,
                                                  "Host function returned a structurally stale object handle"));
        }
        GarbageCollector& gc = state->getGlobalState().getGC();
        Userdata* object = gc.createRoot<Userdata>(sizeof(luax::ObjectHandle));
        try {
            initializeHostObjectHandle(*object, handle);
            state->pushValue(Value(object));
        } catch (...) {
            gc.removeRoot(object);
            gc.destroyManagedObject(object);
            throw;
        }
        gc.removeRoot(object);
        return;
    }
    }
    throw HostCallError(
        hostBoundaryError(luax::ErrorCode::unsupported_value, "Host function returned an unsupported value"));
}

i32 callHostFunction(LuaState* state, Function& function, usize argumentStart, i32 argumentCount) {
    luax::HostFunction* host = function.getHostFunction();
    if (host == nullptr) {
        throw RuntimeError("VM host function is missing its typed callback");
    }
    luax::detail::HostCallMeter* meter = state->getGlobalState().getHostCallMeter();
    if (meter == nullptr) {
        throw RuntimeError("VM host function is missing its invocation boundary meter");
    }
    const luax::detail::HostFunctionLimits limits = luax::detail::HostFunctionAccess::limits(*host);
    if (argumentCount < 0 || static_cast<usize>(argumentCount) > limits.maxArguments) {
        throw HostCallError(
            hostBoundaryError(luax::ErrorCode::resource_limit, "Host function argument count limit exceeded"));
    }

    LuaOwnedVector<luax::OwnedValue> ownedArguments(
        LuaSnapshotStdAllocator<luax::OwnedValue>(state->getGlobalState().getAllocator()));
    ownedArguments.reserve(static_cast<usize>(argumentCount));
    usize argumentStringBytes = 0;
    usize argumentBufferBytes = 0;
    for (i32 index = 0; index < argumentCount; ++index) {
        const Value& argument = state->getStack().at(argumentStart + static_cast<usize>(index));
        chargeHostCrossing(*meter, luax::HostResourceKind::argument_bytes, measureLuaHostValue(argument));
        ownedArguments.push_back(detachHostArgument(argument,
                                                    argumentStringBytes, argumentBufferBytes, limits));
    }
    LuaOwnedVector<luax::ValueView> argumentViews(
        LuaSnapshotStdAllocator<luax::ValueView>(state->getGlobalState().getAllocator()));
    argumentViews.reserve(ownedArguments.size());
    for (const luax::OwnedValue& value : ownedArguments) {
        argumentViews.emplace_back(value);
    }

    luax::Result<luax::HostStep> invoked = [&]() -> luax::Result<luax::HostStep> {
        try {
            return luax::detail::HostFunctionAccess::invoke(*host, argumentViews, *meter);
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception& error) {
            throw HostCallError(
                hostBoundaryError(luax::ErrorCode::internal_error,
                                  boundedHostText(luax::Str("Host function threw an exception: ") + error.what(),
                                                  limits.maxDiagnosticBytes),
                                  luax::StopReason::runtime_fault));
        } catch (...) {
            throw HostCallError(hostBoundaryError(luax::ErrorCode::internal_error,
                                                  "Host function threw a non-standard exception",
                                                  luax::StopReason::runtime_fault));
        }
    }();
    if (!invoked) {
        chargeHostDiagnostic(*meter, invoked.error(), limits.maxDiagnosticBytes);
        throw HostCallError(boundedHostError(invoked.error(), limits.maxDiagnosticBytes));
    }
    if (invoked->kind() == luax::HostStepKind::suspended) {
        if (state->getThread() != nullptr || state->getHostCallDepth() != 1) {
            throw HostCallError(hostBoundaryError(
                luax::ErrorCode::invalid_state,
                "Host suspension cannot cross a Lua coroutine or nested native call frame"));
        }
        luax::HostSuspend* suspension = invoked->suspensionIf();
        if (suspension == nullptr) {
            throw HostCallError(hostBoundaryError(luax::ErrorCode::internal_error,
                                                  "Host suspension payload is missing"));
        }
        if (auto status = meter->suspend(std::move(*suspension)); !status) {
            throw HostCallError(std::move(status).error());
        }
        state->setYieldResults(0);
        state->setStatus(ThreadStatus::Yield);
        return 0;
    }
    const luax::Span<const luax::OwnedValue> results = invoked->values();
    if (results.size() > limits.maxResults || results.size() > static_cast<usize>(std::numeric_limits<i32>::max())) {
        throw HostCallError(
            hostBoundaryError(luax::ErrorCode::resource_limit, "Host function result count limit exceeded"));
    }

    usize resultStringBytes = 0;
    usize resultBufferBytes = 0;
    for (const luax::OwnedValue& value : results) {
        chargeHostCrossing(*meter, luax::HostResourceKind::result_bytes, luax::measureHostValue(value.view()));
        pushHostResult(state, *host, value, resultStringBytes, resultBufferBytes, limits);
    }
    return static_cast<i32>(results.size());
}

i32 callNativeFunction(LuaState* state, Function& function, usize argumentStart, i32 argumentCount) {
    NativeCallFrame frame(*state, function, function.getEnv(), argumentStart, argumentCount);
    function.callNativeFunction(frame);
    const usize resultCount = frame.results().size();
    if (resultCount > static_cast<usize>(std::numeric_limits<i32>::max())) {
        throw RuntimeError("typed native function returned too many results");
    }
    return static_cast<i32>(resultCount);
}

bool precallImpl(LuaState* L, i32 funcIndex, i32 nArgs, i32 nResults, const OwnedStr& callTargetName,
                 CallTargetNameResolver resolver = nullptr, void* resolverContext = nullptr);

} // 命名空间

void postcall(LuaState* L, i32 funcPos, i32 wantedResults, usize firstResult) {
    Stack& stack = L->getStack();
    const usize resultDestination = static_cast<usize>(funcPos);
    const usize oldTop = L->getAbsoluteTop();
    usize newTop = resultDestination;

    if (firstResult == 0) {
        i32 actualResults = static_cast<i32>(oldTop) - funcPos;
        if (wantedResults >= 0) {
            if (actualResults < wantedResults) {
                while (actualResults < wantedResults) {
                    if (newTop + static_cast<usize>(actualResults) >= stack.size())
                        stack.push(Value());
                    else
                        stack.at(newTop + static_cast<usize>(actualResults)) = Value();
                    actualResults++;
                }
            }
            actualResults = wantedResults;
        }
        newTop = resultDestination + static_cast<usize>(actualResults);
    } else {
        const i32 availableResults = static_cast<i32>(oldTop - firstResult);
        const i32 resultCount = (wantedResults < 0) ? availableResults : wantedResults;
        const i32 copyCount = std::min(availableResults, resultCount);

        /**
         * @brief 按重叠方向安全移动 Lua 返回值。
         *
         * Lua 返回值通常向下覆盖已消费的函数和参数。辅助逻辑需同时适配两个重叠方向，确保所有
         * 保留结果在复制前均不会被覆盖。
         */
        if (resultDestination > firstResult && resultDestination < firstResult + static_cast<usize>(copyCount)) {
            for (i32 i = copyCount; i > 0; --i) {
                stack[resultDestination + static_cast<usize>(i - 1)] = stack[firstResult + static_cast<usize>(i - 1)];
            }
        } else {
            for (i32 i = 0; i < copyCount; ++i) {
                const usize src = firstResult + static_cast<usize>(i);
                const usize dst = resultDestination + static_cast<usize>(i);
                if (shouldDumpBytecode(L)) {
                    std::fprintf(stderr, "[POSTCALL] copy stack[%zu] -> stack[%zu] val=", src, dst);
                    if (stack[src].isNumber())
                        std::fprintf(stderr, "%g", stack[src].asNumber());
                    else if (stack[src].isInteger())
                        std::fprintf(stderr, "%lld", static_cast<long long>(stack[src].asInteger()));
                    else if (stack[src].isNil())
                        std::fprintf(stderr, "nil");
                    else
                        std::fprintf(stderr, "other");
                    std::fprintf(stderr, "\n");
                }

                stack[dst] = stack[src];
            }
        }

        for (i32 i = copyCount; i < resultCount; ++i) {
            const usize slot = resultDestination + static_cast<usize>(i);
            if (slot >= stack.size()) {
                stack.push(Value());
            } else {
                stack[slot] = Value();
            }
        }
        newTop = resultDestination + static_cast<usize>(resultCount);
    }

    /**
     * @brief 在降低逻辑栈顶前清理调用者垃圾回收扫描窗口。
     *
     * 结果已稳定存放在目标位置，此时清除仍位于调用者宽扫描窗口内的已消费函数、参数与多余
     * 结果槽。
     */
    const usize clearEnd = std::min(oldTop, stack.size());
    for (usize slot = newTop; slot < clearEnd; ++slot) {
        stack[slot] = Value();
    }

    L->setAbsoluteTop(newTop);

    /**
     * @brief 仅移除 C 调用帧在调用者上方预留的物理尾部栈槽。
     *
     * 此处绝不扩大已返回的 Lua 调用帧，也不缩小到活动调用者寄存器窗口或开放 MULTRET
     * 结果范围以下。
     */
    usize callerFrameTop = newTop;
    const usize currentFrame = L->getCurrentCI();
    LuaVector<CallInfo>& callStack = L->getCallStack();
    if (currentFrame < callStack.size()) {
        const bool calleeStillActive = currentFrame > 0 && callStack[currentFrame].func == resultDestination;
        const usize callerFrame = calleeStillActive ? currentFrame - 1 : currentFrame;
        callerFrameTop = std::max(callerFrameTop, callStack[callerFrame].top);
    }
    if (stack.size() > callerFrameTop) {
        stack.setTop(callerFrameTop);
    }
}

bool precall(LuaState* L, i32 funcIndex, i32 nArgs, i32 nResults) {
    return precallImpl(L, funcIndex, nArgs, nResults, OwnedStr());
}

bool precallWithName(LuaState* L, i32 funcIndex, i32 nArgs, i32 nResults, const OwnedStr& callTargetName) {
    return precallImpl(L, funcIndex, nArgs, nResults, callTargetName);
}

bool precallWithNameResolver(LuaState* L, i32 funcIndex, i32 nArgs, i32 nResults, CallTargetNameResolver resolver,
                             void* resolverContext) {
    return precallImpl(L, funcIndex, nArgs, nResults, OwnedStr(), resolver, resolverContext);
}

namespace {

bool precallImpl(LuaState* L, i32 funcIndex, i32 nArgs, i32 nResults, const OwnedStr& callTargetName,
                 CallTargetNameResolver resolver, void* resolverContext) {
    Stack& stack = L->getStack();
    CallInfo& currentCI = L->getCurrentCallInfo();
    usize funcPos = currentCI.base + funcIndex;
    Value funcVal = stack.at(funcPos);

    if (!funcVal.isFunction()) {
        Value tm = getMetamethodByObject(L, funcVal, TMS::TM_CALL);
        if (tm.isNil() || !tm.isFunction()) {
            OwnedStr resolvedName = callTargetName;
            if (resolvedName.empty() && resolver) {
                resolvedName = resolver(resolverContext);
            }
            throw RuntimeError(formatCallTypeError(funcVal, resolvedName));
        }

        Value originalFunc = funcVal;
        i32 actualCallArgs = nArgs;
        const bool variableArgCall = actualCallArgs < 0;
        if (variableArgCall) {
            actualCallArgs = static_cast<i32>(L->getAbsoluteTop()) - static_cast<i32>(funcPos + 1);
        }

        LuaVector<Value> args(LuaStdAllocator<Value>(L->getGlobalState().getAllocator()));
        args.reserve(static_cast<usize>(actualCallArgs));
        for (i32 i = 1; i <= actualCallArgs; i++)
            args.push_back(stack.at(funcPos + i));

        while (stack.size() < funcPos + 2 + args.size()) {
            stack.push(Value());
        }
        stack.at(funcPos) = tm;
        stack.at(funcPos + 1) = originalFunc;
        for (usize i = 0; i < args.size(); i++)
            stack.at(funcPos + 2 + i) = args[i];
        nArgs = actualCallArgs + 1;
        if (variableArgCall) {
            L->setAbsoluteTop(funcPos + 1 + static_cast<usize>(nArgs));
        }

        funcVal = stack.at(funcPos);
        if (!funcVal.isFunction()) {
            throw RuntimeError("VM::precall: __call metamethod is not a function");
        }
    }

    Function* func = funcVal.asFunction();

    if (func->isNativeCallable()) {
        i32 actualNArgs = nArgs;
        if (nArgs < 0) {
            actualNArgs = static_cast<i32>(L->getAbsoluteTop()) - static_cast<i32>(funcPos + 1);
        }

        CallInfo& ci = L->pushCallInfo();
        ci.func = funcPos;
        ci.base = funcPos + 1;
        ci.top = funcPos + 1 + actualNArgs + 20;
        ci.nresults = nResults;
        ci.savedpc = nullptr;
        ci.tailcalls = 0;

        while (stack.size() < ci.top)
            stack.push(Value());
        /**
         * @brief 为更宽的 C 调用帧复用栈槽前清除非参数窗口。
         *
         * 调用返回后 Stack 会保留备用物理栈槽。保守垃圾回收会扫描 ci.top，因此绝不能看到
         * 旧调用帧遗留的指针；这些指针指向的对象可能已经被回收。
         */
        const usize argumentTop = funcPos + 1 + static_cast<usize>(actualNArgs);
        for (usize slot = argumentTop; slot < ci.top; ++slot) {
            stack[slot] = Value();
        }
        L->setAbsoluteTop(funcPos + 1 + actualNArgs);

        dispatchCallHook(L);

        i32 nReturnValues = 0;
        if (func->isHostFunction()) {
            nReturnValues = callHostFunction(L, *func, funcPos + 1, actualNArgs);
        } else if (func->isNativeFunction()) {
            nReturnValues = callNativeFunction(L, *func, funcPos + 1, actualNArgs);
        } else {
            throw RuntimeError("VM encountered an invalid native callable");
        }

        if (L->getStatus() == ThreadStatus::Yield) {
            return false;
        }

        dispatchReturnHook(L);

        usize currentTop = L->getAbsoluteTop();
        usize firstResult = currentTop - static_cast<usize>(nReturnValues);
        postcall(L, static_cast<i32>(funcPos), nResults, firstResult);

        L->popCallInfo();
        return false;
    }

    Proto* proto = func->getProto();
    i32 actualArgs = nArgs;
    if (nArgs < 0) {
        actualArgs = static_cast<i32>(L->getAbsoluteTop()) - static_cast<i32>(funcPos + 1);
    }

    i32 numParams = proto->getNumParams();
    usize base;
    Table* compatArgTable = nullptr;

    if (proto->isVararg()) {
        usize oldBase = funcPos + 1;
        usize minArgsTop = oldBase + static_cast<usize>(numParams);
        while (stack.size() < minArgsTop) {
            stack.push(Value());
        }
        for (i32 i = actualArgs; i < numParams; i++) {
            stack[oldBase + static_cast<usize>(i)] = Value();
        }
        if (actualArgs < numParams) {
            actualArgs = numParams;
        }
        i32 nVarargs = actualArgs - numParams;
        if ((proto->getVarargFlags() & VARARG_NEEDSARG) != 0) {
            compatArgTable = L->getGlobalState().getGC().create<Table>();

            for (i32 i = 0; i < nVarargs; i++) {
                compatArgTable->set(Value(static_cast<LuaNumber>(i + 1)),
                                    stack[oldBase + static_cast<usize>(numParams + i)]);
            }

            GCString* nKey = L->getGlobalState().getStringPool().intern("n");
            compatArgTable->set(Value(nKey), Value(static_cast<LuaNumber>(nVarargs)));
        }
        base = oldBase + static_cast<usize>(actualArgs);
        usize fixedTop = base + static_cast<usize>(numParams);
        if (stack.size() < fixedTop) {
            stack.setTop(fixedTop);
        }
        for (i32 i = 0; i < numParams; i++) {
            stack[base + static_cast<usize>(i)] = stack[oldBase + static_cast<usize>(i)];
            stack[oldBase + i] = Value();
        }
    } else {
        base = funcPos + 1;
        usize minArgsTop = base + static_cast<usize>(numParams);
        while (stack.size() < minArgsTop) {
            stack.push(Value());
        }
        for (i32 i = actualArgs; i < numParams; i++) {
            stack[base + static_cast<usize>(i)] = Value();
        }
        if (actualArgs < numParams) {
            actualArgs = numParams;
        }
    }

    CallInfo& ci = L->pushCallInfo();
    ci.func = funcPos;
    ci.base = base;
    ci.top = base + proto->getMaxStackSize();
    ci.nresults = nResults;
    ci.savedpc = nullptr;
    ci.tailcalls = 0;

    while (stack.size() < ci.top)
        stack.push(Value());
    /**
     * @brief 初始化每个非参数寄存器，即使底层 Stack 已因先前调用帧而足够大。
     *
     * 宽范围垃圾回收根扫描会遍历整个 Lua 寄存器窗口；若保留陈旧值，其原对象被清扫后仍会
     * 被误认为存活的垃圾回收指针。
     */
    const usize firstLocal = base + static_cast<usize>(numParams);
    for (usize slot = firstLocal; slot < ci.top; ++slot) {
        stack[slot] = Value();
    }
    if (compatArgTable != nullptr) {
        stack[base + static_cast<usize>(numParams)] = Value(compatArgTable);
    }
    L->setAbsoluteTop(ci.top);

    dispatchCallHook(L);

    return true;
}

} // 命名空间

void reuseCurrentFrameForTailCall(LuaState* L, usize callerIndex, usize callerFunc, i32 callerTailcalls) {
    Stack& stack = L->getStack();
    CallInfo callee = L->getCurrentCallInfo();

    usize src = callee.func;
    usize dst = callerFunc;
    usize count = callee.top - callee.func;

    if (src != dst && count > 0) {
        if (dst < src) {
            for (usize i = 0; i < count; i++) {
                stack[dst + i] = stack[src + i];
            }
        } else {
            for (usize i = count; i > 0; i--) {
                stack[dst + i - 1] = stack[src + i - 1];
            }
        }
    }

    i64 offset = static_cast<i64>(dst) - static_cast<i64>(src);
    auto adjustIndex = [offset](usize index) -> usize { return static_cast<usize>(static_cast<i64>(index) + offset); };

    callee.func = adjustIndex(callee.func);
    callee.base = adjustIndex(callee.base);
    callee.top = adjustIndex(callee.top);
    callee.savedpc = nullptr;
    callee.tailcalls = callerTailcalls + 1;
    callee.hookLine = -1;
    callee.hookPc = -1;

    L->popCallInfo();
    L->getCallStack()[callerIndex] = callee;
    stack.setTop(callee.top);
    L->setAbsoluteTop(callee.top);
}

} // 命名空间 luax::core::VM::detail
