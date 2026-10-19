#pragma once

/**
 * @file vm_internal.hpp
 * @brief 各实现分片共享的 VM 内部辅助函数
 */

#include "common/lua_error.hpp"
#include "common/lua_types.hpp"
#include "bytecode/opcode.hpp"
#include "core/value.hpp"
#include "runtime/runtime_services.hpp"

#include <exception>
#include <expected>
#include <new>
#include <utility>

namespace luax::core {

class LuaState;
class Function;
class Proto;

namespace VM::detail {

inline luax::Unexpect<RuntimeError> mapExceptionToUnexpected(const LuaError& error) {
    if (error.hasErrorObject()) {
        return std::unexpected(RuntimeError(error.getErrorObject()));
    }
    return std::unexpected(RuntimeError(error.what()));
}

inline luax::Unexpect<RuntimeError> mapExceptionToUnexpected(const std::exception& error) {
    return std::unexpected(RuntimeError(error.what()));
}

template <typename T, typename Fn> [[nodiscard]] luax::Expect<T, RuntimeError> captureRuntimeErrors(Fn&& fn) {
    try {
        return std::forward<Fn>(fn)();
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const RuntimeError& error) {
        return std::unexpected(error);
    } catch (const LuaError& error) {
        return mapExceptionToUnexpected(error);
    } catch (const std::exception& error) {
        return mapExceptionToUnexpected(error);
    }
}

void dispatchCallHook(LuaState* L);
void dispatchReturnHook(LuaState* L);
void dispatchCountHook(LuaState* L);
void dispatchLineHook(LuaState* L, Proto* proto, usize pc);
bool shouldDumpBytecode(LuaState* L);
void emitInstructionTrace(LuaState* L, Proto* proto, Value* base, usize instructionPc, Instruction inst, i32 callDepth);
OwnedVec<Value> captureTraceRegisters(LuaState* L, usize frameBase, i32 maxStack);
void emitInstructionTraceDiff(Proto* proto, LuaState* L, usize frameBase, usize instructionPc, Instruction inst,
                              i32 callDepth, const OwnedVec<Value>& before);
void emitCallTrace(LuaState* L, Proto* proto, Value* base, usize instructionPc, i32 registerIndex, i32 callDepth);
void emitReturnTrace(LuaState* L, Proto* proto, usize instructionPc, i32 callDepth);

void gettable(LuaState* L, Value t, const Value& key, Value& result);
void settable(LuaState* L, Value t, const Value& key, const Value& val);
// 整数精确语义由调用方处理；此处仅提取 number，不解析字符串。
bool tryToNumber(const Value& value, LuaNumber& result);
void arith(LuaState* L, Value& result, const Value& left, const Value& right, OpCode op);
void execArithmetic(LuaState* L, Proto* proto, Value*& base, i32 a, i32 b, i32 c, OpCode op);
bool equal(LuaState* L, const Value& left, const Value& right);
bool lessThan(LuaState* L, const Value& left, const Value& right);
bool lessEqual(LuaState* L, const Value& left, const Value& right);
void unaryMinus(LuaState* L, Value& result, const Value& val);
void length(LuaState* L, Value& result, const Value& val);
void concat(RuntimeServices& services, LuaState* L, Value* base, i32 a, i32 b, i32 c);

bool precall(LuaState* L, i32 funcIndex, i32 nArgs, i32 nResults);
bool precallWithName(LuaState* L, i32 funcIndex, i32 nArgs, i32 nResults, const OwnedStr& callTargetName);
using CallTargetNameResolver = OwnedStr (*)(void* context);
bool precallWithNameResolver(LuaState* L, i32 funcIndex, i32 nArgs, i32 nResults, CallTargetNameResolver resolver,
                             void* resolverContext);
void postcall(LuaState* L, i32 funcPos, i32 wantedResults, usize firstResult = 0);
void reuseCurrentFrameForTailCall(LuaState* L, usize callerIndex, usize callerFunc, i32 callerTailcalls);

void setList(LuaState* L, Value* base, i32 a, i32 b, i32 c);
void closure(LuaState* L, Value* base, Proto* currentProto, Function* currentFunc, usize& pc, i32 a, i32 bx);
void vararg(LuaState* L, Value*& base, Proto* proto, i32 a, i32 b);
void tforLoop(LuaState* L, Value*& base, Proto* proto, usize& pc, i32 a, i32 c);

} // 命名空间 VM::detail

} // 命名空间 luax::core
