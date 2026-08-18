/**
 * @file debuglib.cpp
 * @brief Lua 调试库实现
 *
 * 使用现代 C++ 流式注册 API。
 *
 * @author Lua C++ 项目
 * @date 2026-04-10
 */

#include "lib/debuglib.hpp"

#include "lua.h"

#include "compiler/codegen/codegen.hpp"
#include "compiler/opcode.hpp"
#include "compiler/parser/parser.hpp"
#include "common/number_conversion.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/thread.hpp"
#include "core/upvalue.hpp"
#include "core/userdata.hpp"
#include "lib/baselib.hpp"
#include "lib/lib_manager.hpp"
#include "lib/numeric_args.hpp"
#include "lib/lib_registry.hpp"
#include "runtime/runtime_services.hpp"
#include "vm/state/call_info.hpp"
#include "vm/vm.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <iostream>

namespace Lua {

namespace {

// =====================================================================
// 内部辅助函数
// =====================================================================

constexpr usize SHORT_SRC_LIMIT = 60;

GCString* internString(LuaState* L, StrView value) {
    return L->getGlobalState().getStringPool().intern(value);
}

GCString* internString(LuaState* L, const char* value) {
    return internString(L, value ? StrView(value) : StrView(""));
}

GCString* internEmptyString(LuaState* L) {
    return internString(L, "");
}

void setField(Table* table, LuaState* L, const char* key, const Value& value) {
    table->set(Value(internString(L, key)), value);
}

void setStringField(Table* table, LuaState* L, const char* key, StrView value) {
    setField(table, L, key, Value(internString(L, value)));
}

void setNumberField(Table* table, LuaState* L, const char* key, i32 value) {
    setField(table, L, key, StandardNumeric::discreteValue(L, value));
}

Str makeShortSource(StrView source) {
    if (source.empty()) {
        return "[string \"\"]";
    }

    if (source.front() == '=') {
        StrView literal = source.substr(1);
        if (literal.size() <= SHORT_SRC_LIMIT) {
            return Str(literal);
        }
        return Str(literal.substr(0, SHORT_SRC_LIMIT));
    }

    if (source.front() == '@') {
        StrView filename = source.substr(1);
        if (filename.size() <= SHORT_SRC_LIMIT) {
            return Str(filename);
        }
        constexpr usize prefix = 3;
        return "..." + Str(filename.substr(filename.size() - (SHORT_SRC_LIMIT - prefix)));
    }

    constexpr StrView open = "[string \"";
    constexpr StrView close = "\"]";
    constexpr StrView ellipsis = "...";
    const usize newline = source.find_first_of("\r\n");
    const bool hasNewline = newline != StrView::npos;
    StrView body = source.substr(0, hasNewline ? newline : source.size());

    const usize overhead = open.size() + close.size();
    const usize maxBody = SHORT_SRC_LIMIT > overhead ? SHORT_SRC_LIMIT - overhead : 0;
    bool truncated = hasNewline || body.size() > maxBody;
    if (truncated && maxBody > ellipsis.size()) {
        body = body.substr(0, maxBody - ellipsis.size());
    } else if (body.size() > maxBody) {
        body = body.substr(0, maxBody);
    }

    Str result(open);
    result.append(body);
    if (truncated) {
        result.append(ellipsis);
    }
    result.append(close);
    return result;
}

LuaState* getThreadArgument(LuaState* L, i32& argBase) {
    argBase = 1;
    if (L->getTop() >= 1 && L->at(1).isThread()) {
        argBase = 2;
        return L->at(1).asThread()->getLuaState();
    }
    return L;
}

Function* functionFromCallInfo(LuaState* ownerL, const CallInfo& ci) {
    Stack& stack = ownerL->getStack();
    if (ci.func >= stack.size()) {
        return nullptr;
    }

    Value& funcValue = stack[ci.func];
    if (!funcValue.isFunction()) {
        return nullptr;
    }

    return funcValue.asFunction();
}

struct DebugFrameRef {
    Function* func = nullptr;
    const CallInfo* ci = nullptr;
    usize stackIndex = 0;
};

enum class StackLevelKind {
    Invalid,
    Physical,
    Tail,
};

StackLevelKind resolveStackLevelKind(LuaState* ownerL, i32 level, DebugFrameRef& outFrame) {
    if (level < 0) {
        return StackLevelKind::Invalid;
    }

    usize currentIndex = ownerL->getCurrentCI();
    LuaVector<CallInfo>& frames = ownerL->getCallStack();
    if (currentIndex >= frames.size()) {
        return StackLevelKind::Invalid;
    }

    usize targetIndex = currentIndex;
    while (level > 0 && targetIndex > 0) {
        const CallInfo& ci = frames[targetIndex];
        --level;
        level -= ci.tailcalls;
        --targetIndex;
    }

    if (level < 0) {
        return StackLevelKind::Tail;
    }
    if (level > 0) {
        return StackLevelKind::Invalid;
    }

    const CallInfo& ci = frames[targetIndex];
    Function* func = functionFromCallInfo(ownerL, ci);
    if (func == nullptr) {
        return StackLevelKind::Invalid;
    }

    outFrame.func = func;
    outFrame.ci = &ci;
    outFrame.stackIndex = targetIndex;
    return StackLevelKind::Physical;
}

bool resolveStackLevel(LuaState* ownerL, i32 level, DebugFrameRef& outFrame) {
    return resolveStackLevelKind(ownerL, level, outFrame) == StackLevelKind::Physical;
}

i32 currentPcForFrame(Function* func, const CallInfo* ci) {
    if (func == nullptr || ci == nullptr || func->isCFunction()) {
        return 0;
    }

    Proto* proto = func->getProto();
    if (proto == nullptr) {
        return 0;
    }

    const LuaReallocVector<Instruction>& code = proto->getCode();
    if (code.empty() || ci->savedpc == nullptr) {
        return 0;
    }

    i32 pc = static_cast<i32>(ci->savedpc - code.data()) - 1;
    if (pc < 0) {
        pc = 0;
    }
    if (pc >= static_cast<i32>(code.size())) {
        pc = static_cast<i32>(code.size()) - 1;
    }

    return pc;
}

i32 currentLineForFrame(Function* func, const CallInfo* ci) {
    if (func == nullptr || ci == nullptr || func->isCFunction()) {
        return -1;
    }

    Proto* proto = func->getProto();
    if (proto == nullptr) {
        return -1;
    }

    return proto->getLine(static_cast<usize>(currentPcForFrame(func, ci)));
}

const LocVar* resolveLocalInfo(Function* func, const CallInfo* ci, i32 localNumber, bool activeFrame) {
    if (func == nullptr || func->isCFunction() || localNumber <= 0) {
        return nullptr;
    }

    Proto* proto = func->getProto();
    if (proto == nullptr) {
        return nullptr;
    }

    i32 pc = activeFrame ? currentPcForFrame(func, ci) : 0;
    return proto->getLocalVarInfo(localNumber, pc);
}

bool getTemporaryLocalSlot(LuaState* ownerL, const DebugFrameRef& frame, i32 localNumber, usize& outSlot) {
    if (ownerL == nullptr || frame.ci == nullptr || localNumber <= 0) {
        return false;
    }

    usize absSlot = frame.ci->base + static_cast<usize>(localNumber - 1);
    usize limit = ownerL->getStack().size();
    if (frame.stackIndex == ownerL->getCurrentCI()) {
        limit = std::min(limit, ownerL->getAbsoluteTop());
    } else {
        limit = std::min(limit, frame.ci->top);
    }

    if (frame.func != nullptr && frame.func->isLuaFunction()) {
        Proto* proto = frame.func->getProto();
        if (proto != nullptr && frame.ci->savedpc != nullptr) {
            i32 pc = currentPcForFrame(frame.func, frame.ci);
            if (pc >= 0 && pc < static_cast<i32>(proto->getInstructionCount())) {
                Instruction inst = proto->getInstruction(static_cast<usize>(pc));
                OpCode op = GET_OPCODE(inst);
                if (op == OpCode::CALL || op == OpCode::TAILCALL) {
                    limit = std::min(limit, frame.ci->base + static_cast<usize>(GETARG_A(inst)));
                }
            }
        }
    }

    if (absSlot >= limit) {
        return false;
    }

    const Value& value = ownerL->getStack().at(absSlot);
    if (value.isNil()) {
        return false;
    }

    outSlot = absSlot;
    return true;
}

GCString* upvalueNameOrEmpty(LuaState* L, Function* func, usize index) {
    if (func == nullptr) {
        return nullptr;
    }

    if (func->isLuaFunction()) {
        Proto* proto = func->getProto();
        if (proto != nullptr) {
            if (GCString* name = proto->getUpvalueName(index)) {
                return name;
            }
        }
    }

    return internEmptyString(L);
}

Table* createGCManagedTable(LuaState* L) {
    return L->getGlobalState().getGC().create<Table>();
}

void populateInfoS(Table* info, LuaState* L, Function* func, const CallInfo* ci) {
    if (func == nullptr) {
        return;
    }

    if (func->isCFunction()) {
        setStringField(info, L, "source", "=[C]");
        setStringField(info, L, "short_src", "[C]");
        setStringField(info, L, "what", "C");
        setNumberField(info, L, "linedefined", -1);
        setNumberField(info, L, "lastlinedefined", -1);
        setNumberField(info, L, "currentline", -1);
        return;
    }

    Proto* proto = func->getProto();
    StrView source = proto && proto->getSource() ? proto->getSource()->view() : StrView("=?");

    setStringField(info, L, "source", source);
    setStringField(info, L, "short_src", makeShortSource(source));
    setStringField(info, L, "what", (proto && proto->getLineDefined() == 0) ? StrView("main") : StrView("Lua"));
    setNumberField(info, L, "linedefined", proto ? proto->getLineDefined() : -1);
    setNumberField(info, L, "lastlinedefined", proto ? proto->getLastLineDefined() : -1);
    setNumberField(info, L, "currentline", currentLineForFrame(func, ci));
}

void populateTailInfoS(Table* info, LuaState* L) {
    setStringField(info, L, "source", "=(tail call)");
    setStringField(info, L, "short_src", "(tail call)");
    setStringField(info, L, "what", "tail");
    setNumberField(info, L, "linedefined", -1);
    setNumberField(info, L, "lastlinedefined", -1);
    setNumberField(info, L, "currentline", -1);
}

void populateInfoU(Table* info, LuaState* L, Function* func) {
    if (func == nullptr) {
        return;
    }

    setNumberField(info, L, "nups", static_cast<i32>(func->getNumUpvalues()));
}

bool isValidGetInfoOption(char option) {
    switch (option) {
    case 'S':
    case 'l':
    case 'u':
    case 'n':
    case 'L':
    case 'f':
        return true;
    default:
        return false;
    }
}

GCString* stringConstantOrQuestion(LuaState* L, Proto* proto, i32 index) {
    if (proto != nullptr && index >= 0 && static_cast<usize>(index) < proto->getConstantCount()) {
        Value constant = proto->getConstant(static_cast<usize>(index));
        if (constant.isString()) {
            return constant.asString();
        }
    }

    return internString(L, "?");
}

GCString* rkNameOrQuestion(LuaState* L, Proto* proto, i32 operand) {
    if (ISK(operand)) {
        return stringConstantOrQuestion(L, proto, INDEXK(operand));
    }

    return internString(L, "?");
}

GCString* activeLocalNameForRegister(Proto* proto, i32 reg, i32 pc) {
    if (proto == nullptr || reg < 0) {
        return nullptr;
    }

    GCString* bestMatch = nullptr;
    i32 bestStartPc = -1;
    for (usize i = 0; i < proto->getLocVarCount(); i++) {
        const LocVar& local = proto->getLocVar(i);
        if (local.varname == nullptr || local.reg != reg) {
            continue;
        }
        if (local.startpc <= pc && pc < local.endpc && local.startpc >= bestStartPc) {
            bestMatch = local.varname;
            bestStartPc = local.startpc;
        }
    }

    return bestMatch;
}

bool instructionWritesRegister(Instruction instruction, i32 reg) {
    OpCode op = GET_OPCODE(instruction);
    i32 a = GETARG_A(instruction);

    switch (op) {
    case OpCode::MOVE:
    case OpCode::LOADK:
    case OpCode::LOADBOOL:
    case OpCode::GETUPVAL:
    case OpCode::GETGLOBAL:
    case OpCode::GETTABLE:
    case OpCode::NEWTABLE:
    case OpCode::ADD:
    case OpCode::SUB:
    case OpCode::MUL:
    case OpCode::DIV:
    case OpCode::MOD:
    case OpCode::POW:
    case OpCode::IDIV:
    case OpCode::UNM:
    case OpCode::NOT:
    case OpCode::LEN:
    case OpCode::CONCAT:
    case OpCode::TESTSET:
    case OpCode::CLOSURE:
        return reg == a;

    case OpCode::LOADNIL:
        return a <= reg && reg <= GETARG_B(instruction);

    case OpCode::SELF:
        return reg == a || reg == (a + 1);

    case OpCode::CALL:
    case OpCode::TAILCALL: {
        i32 results = GETARG_C(instruction) - 1;
        if (results == MULTRET) {
            return reg >= a;
        }
        return results > 0 && a <= reg && reg < (a + results);
    }

    case OpCode::VARARG: {
        i32 results = GETARG_B(instruction) - 1;
        if (results == MULTRET) {
            return reg >= a;
        }
        return results >= 0 && a <= reg && reg < (a + results);
    }

    case OpCode::TFORLOOP:
        return reg >= (a + 3) && reg <= (a + 2 + GETARG_C(instruction));

    case OpCode::FORLOOP:
        return reg == a || reg == (a + 3);

    default:
        return false;
    }
}

bool findRegisterSetter(Proto* proto, i32 pc, i32 reg, i32& setterPc, Instruction& setter) {
    if (proto == nullptr || reg < 0) {
        return false;
    }

    const LuaReallocVector<Instruction>& code = proto->getCode();
    i32 upperBound = std::min(pc - 1, static_cast<i32>(code.size()) - 1);
    for (i32 i = upperBound; i >= 0; i--) {
        Instruction instruction = code[static_cast<usize>(i)];
        if (instructionWritesRegister(instruction, reg)) {
            setterPc = i;
            setter = instruction;
            return true;
        }
    }

    return false;
}

const char* inferObjectName(LuaState* L, Proto* proto, i32 pc, i32 reg, GCString*& outName, i32 depth = 0) {
    if (proto == nullptr || reg < 0 || pc < 0 || depth > 16) {
        return nullptr;
    }

    if (GCString* localName = activeLocalNameForRegister(proto, reg, pc)) {
        outName = localName;
        return "local";
    }

    Instruction setter = 0;
    i32 setterPc = -1;
    if (!findRegisterSetter(proto, pc, reg, setterPc, setter)) {
        return nullptr;
    }

    switch (GET_OPCODE(setter)) {
    case OpCode::GETGLOBAL:
        outName = stringConstantOrQuestion(L, proto, GETARG_Bx(setter));
        return "global";

    case OpCode::MOVE: {
        i32 a = GETARG_A(setter);
        i32 b = GETARG_B(setter);
        if (b < a) {
            return inferObjectName(L, proto, setterPc, b, outName, depth + 1);
        }
        break;
    }

    case OpCode::GETTABLE:
        outName = rkNameOrQuestion(L, proto, GETARG_C(setter));
        return "field";

    case OpCode::GETUPVAL: {
        GCString* upvalueName = proto->getUpvalueName(static_cast<usize>(GETARG_B(setter)));
        outName = upvalueName ? upvalueName : internString(L, "?");
        return "upvalue";
    }

    case OpCode::SELF:
        outName = rkNameOrQuestion(L, proto, GETARG_C(setter));
        return "method";

    default:
        break;
    }

    return nullptr;
}

void populateInfoN(Table* info, LuaState* L, LuaState* ownerL, const DebugFrameRef& frame) {
    setStringField(info, L, "namewhat", "");

    if (frame.ci == nullptr || frame.stackIndex == 0) {
        return;
    }

    if (frame.func != nullptr && frame.func->isLuaFunction() && frame.ci->tailcalls > 0) {
        return;
    }

    const CallInfo& callerCi = ownerL->getCallStack()[frame.stackIndex - 1];
    Function* callerFunc = functionFromCallInfo(ownerL, callerCi);
    if (callerFunc == nullptr || callerFunc->isCFunction()) {
        return;
    }

    Proto* callerProto = callerFunc->getProto();
    i32 callerPc = currentPcForFrame(callerFunc, &callerCi);
    if (callerProto == nullptr || callerPc < 0 || static_cast<usize>(callerPc) >= callerProto->getInstructionCount()) {
        return;
    }

    Instruction instruction = callerProto->getInstruction(static_cast<usize>(callerPc));
    OpCode op = GET_OPCODE(instruction);

    i32 targetReg = -1;
    if (op == OpCode::CALL || op == OpCode::TAILCALL || op == OpCode::TFORLOOP) {
        targetReg = GETARG_A(instruction);
    }
    if (targetReg < 0) {
        return;
    }

    GCString* name = nullptr;
    const char* nameWhat = inferObjectName(L, callerProto, callerPc, targetReg, name);
    if (nameWhat == nullptr) {
        return;
    }

    setStringField(info, L, "namewhat", nameWhat);
    if (name != nullptr) {
        setField(info, L, "name", Value(name));
    }
}

void populateInfoL(Table* info, LuaState* L, Function* func) {
    if (func == nullptr || func->isCFunction()) {
        return;
    }

    Proto* proto = func->getProto();
    if (proto == nullptr) {
        return;
    }

    Table* lines = createGCManagedTable(L);
    for (i32 line : proto->getLineInfo()) {
        if (line > 0 && line != proto->getLineDefined()) {
            lines->set(Value(static_cast<LuaInteger>(line)), Value(true));
        }
    }
    if (proto->getLastLineDefined() > 0) {
        lines->set(Value(static_cast<LuaInteger>(proto->getLastLineDefined())), Value(true));
    }

    setField(info, L, "activelines", Value(lines));
}

Str describeFunction(Function* func) {
    if (func == nullptr) {
        return "?";
    }

    if (func->isCFunction()) {
        return "C function";
    }

    Proto* proto = func->getProto();
    if (proto == nullptr) {
        return "Lua function";
    }

    Str source = proto->getSource() ? proto->getSource()->c_str() : "?";
    if (proto->getLineDefined() <= 0) {
        return "main chunk";
    }

    return std::format("function <{}:{}>", source, proto->getLineDefined());
}

bool inferFrameCallName(LuaState* ownerL, usize stackIndex, const char*& outNameWhat, GCString*& outName) {
    LuaVector<CallInfo>& frames = ownerL->getCallStack();
    if (stackIndex == 0 || stackIndex >= frames.size()) {
        return false;
    }

    const CallInfo& callerCi = frames[stackIndex - 1];
    Function* callerFunc = functionFromCallInfo(ownerL, callerCi);
    if (callerFunc == nullptr || callerFunc->isCFunction()) {
        return false;
    }

    Proto* callerProto = callerFunc->getProto();
    i32 callerPc = currentPcForFrame(callerFunc, &callerCi);
    if (callerProto == nullptr || callerPc < 0 || static_cast<usize>(callerPc) >= callerProto->getInstructionCount()) {
        return false;
    }

    Instruction instruction = callerProto->getInstruction(static_cast<usize>(callerPc));
    OpCode op = GET_OPCODE(instruction);

    i32 targetReg = -1;
    if (op == OpCode::CALL || op == OpCode::TAILCALL || op == OpCode::TFORLOOP) {
        targetReg = GETARG_A(instruction);
    }
    if (targetReg < 0) {
        return false;
    }

    outNameWhat = inferObjectName(ownerL, callerProto, callerPc, targetReg, outName);
    return outNameWhat != nullptr && outName != nullptr;
}

Str describeNamedCall(const char* nameWhat, GCString* name) {
    if (nameWhat == nullptr || name == nullptr) {
        return "";
    }

    if (std::strcmp(nameWhat, "method") == 0) {
        return std::format("method '{}'", name->c_str());
    }
    return std::format("function '{}'", name->c_str());
}

Str describeCFunctionAtFrame(LuaState* ownerL, usize stackIndex) {
    const char* nameWhat = nullptr;
    GCString* name = nullptr;
    if (!inferFrameCallName(ownerL, stackIndex, nameWhat, name)) {
        return "C function";
    }

    Str namedCall = describeNamedCall(nameWhat, name);
    return namedCall.empty() ? "C function" : namedCall;
}

Str formatFrameLine(LuaState* ownerL, const CallInfo& ci, usize stackIndex) {
    Function* func = functionFromCallInfo(ownerL, ci);
    if (func == nullptr) {
        return "\t?";
    }

    if (func->isCFunction()) {
        return "\t[C]: in " + describeCFunctionAtFrame(ownerL, stackIndex);
    }

    Proto* proto = func->getProto();
    Str source = proto && proto->getSource() ? proto->getSource()->c_str() : "?";
    i32 line = currentLineForFrame(func, &ci);
    if (line < 0 && proto != nullptr) {
        line = proto->getLineDefined();
    }

    Str description = describeFunction(func);
    const char* nameWhat = nullptr;
    GCString* name = nullptr;
    if (inferFrameCallName(ownerL, stackIndex, nameWhat, name)) {
        Str namedCall = describeNamedCall(nameWhat, name);
        if (!namedCall.empty()) {
            description = namedCall;
        }
    }

    if (line > 0) {
        return std::format("\t{}:{}: in {}", source, line, description);
    }
    return std::format("\t{}: in {}", source, description);
}

Str formatTailCallLine() {
    return "\t(tail call): ?";
}

Function* checkFunctionArg(LuaState* L, i32 idx, const char* message) {
    if (!L->isFunction(idx)) {
        L->error(message);
    }
    return L->at(idx).asFunction();
}

i32 checkInteger(LuaState* L, i32 idx, const char* message) {
    try {
        return StandardNumeric::integer32(L, idx, "debug argument");
    } catch (const RuntimeError&) {
        L->error(message);
    }
}

i32 checkPositiveIndex(LuaState* L, i32 idx, const char* message) {
    i32 value = checkInteger(L, idx, message);
    if (value <= 0) {
        L->error(message);
    }
    return value;
}

i32 checkNonNegativeLevel(LuaState* L, i32 idx, const char* message) {
    i32 value = checkInteger(L, idx, message);
    if (value < 0) {
        L->error(message);
    }
    return value;
}

bool parseHookMask(StrView mask, u8& outMask) {
    outMask = 0;

    for (char ch : mask) {
        switch (ch) {
        case 'c':
            outMask |= HookMaskCall;
            break;
        case 'r':
            outMask |= HookMaskReturn;
            break;
        case 'l':
            outMask |= HookMaskLine;
            break;
        default:
            return false;
        }
    }

    return true;
}

Str hookMaskToString(u8 mask) {
    Str result;
    if ((mask & HookMaskCall) != 0) {
        result.push_back('c');
    }
    if ((mask & HookMaskReturn) != 0) {
        result.push_back('r');
    }
    if ((mask & HookMaskLine) != 0) {
        result.push_back('l');
    }
    return result;
}

void runDebugCommand(LuaState* L, const Str& source) {
    RuntimeServices services(L->getGlobalState());

    Parser parser(source, services);
    auto parsed = parser.parse();
    if (!parsed) {
        throw parsed.error();
    }
    Chunk chunk = std::move(*parsed);

    CodeGenerator codegen(services);
    Proto* proto = codegen.generate(chunk, "=(debug command)");
    if (proto == nullptr) {
        throw std::runtime_error("debug.debug: compilation failed");
    }

    Function* func = L->getGlobalState().getGC().create<Function>(proto);
    func->setEnv(L->getGlobalTable());

    usize savedTop = L->getAbsoluteTop();
    try {
        L->pushFunction(func);
        VM::call(services, L, 0, 0);
        L->getStack().setTop(savedTop);
        L->setAbsoluteTop(savedTop);
    } catch (...) {
        L->getStack().setTop(savedTop);
        L->setAbsoluteTop(savedTop);
        throw;
    }
}

} // namespace

// =====================================================================
// debug.getregistry()——获取注册表
// =====================================================================

i32 luaDebug_getregistry(LuaState* L) {
    L->pushTable(L->getGlobalState().getRegistry());
    return 1;
}

// =====================================================================
// debug.getupvalue(func, up)——获取函数上值
// =====================================================================

i32 luaDebug_getupvalue(LuaState* L) {
    Function* func = checkFunctionArg(L, 1, "bad argument #1 to 'getupvalue' (function expected)");
    i32 upIndex = checkInteger(L, 2, "bad argument #2 to 'getupvalue' (valid integer expected)");
    if (upIndex <= 0) {
        L->pushNil();
        return 1;
    }

    Upvalue* upvalue = func->getUpvalue(static_cast<usize>(upIndex - 1));
    if (upvalue == nullptr) {
        L->pushNil();
        return 1;
    }

    GCString* name = upvalueNameOrEmpty(L, func, static_cast<usize>(upIndex - 1));
    L->pushString(name);
    L->pushValue(upvalue->getValue(L->getStack()));
    return 2;
}

// =====================================================================
// debug.setupvalue(func, up, value)——设置函数上值
// =====================================================================

i32 luaDebug_setupvalue(LuaState* L) {
    Function* func = checkFunctionArg(L, 1, "bad argument #1 to 'setupvalue' (function expected)");
    i32 upIndex = checkInteger(L, 2, "bad argument #2 to 'setupvalue' (valid integer expected)");
    if (upIndex <= 0) {
        L->pushNil();
        return 1;
    }

    Upvalue* upvalue = func->getUpvalue(static_cast<usize>(upIndex - 1));
    if (upvalue == nullptr) {
        L->pushNil();
        return 1;
    }

    upvalue->setValue(L->getStack(), L->at(3));
    L->pushString(upvalueNameOrEmpty(L, func, static_cast<usize>(upIndex - 1)));
    return 1;
}

// =====================================================================
// debug.getinfo(thread|func|level [, what])——获取调试信息
// =====================================================================

i32 luaDebug_getinfo(LuaState* L) {
    i32 argBase = 1;
    LuaState* ownerL = getThreadArgument(L, argBase);

    if (L->getTop() < argBase) {
        L->error("bad argument to 'getinfo' (function or level expected)");
    }

    StrView options = "flnSu";
    if (L->getTop() >= argBase + 1) {
        if (!L->isString(argBase + 1)) {
            L->error("bad argument to 'getinfo' (string expected)");
        }
        options = L->toString(argBase + 1);
    }

    for (char option : options) {
        if (!isValidGetInfoOption(option)) {
            L->error("bad argument to 'getinfo' (invalid option)");
        }
    }

    DebugFrameRef frame;
    Function* func = nullptr;
    bool isTailFrame = false;

    if (L->isFunction(argBase)) {
        func = L->at(argBase).asFunction();
    } else if (L->at(argBase).isNumeric() || L->isNumber(argBase)) {
        i32 level = checkNonNegativeLevel(L, argBase, "bad argument to 'getinfo' (stack level expected)");
        StackLevelKind kind = resolveStackLevelKind(ownerL, level, frame);
        if (kind == StackLevelKind::Invalid) {
            L->pushNil();
            return 1;
        }
        if (kind == StackLevelKind::Tail) {
            isTailFrame = true;
        } else {
            func = frame.func;
        }
    } else {
        L->error("bad argument to 'getinfo' (function or level expected)");
    }

    Table* info = createGCManagedTable(L);
    for (char option : options) {
        switch (option) {
        case 'S':
            if (isTailFrame) {
                populateTailInfoS(info, L);
            } else {
                populateInfoS(info, L, func, frame.ci);
            }
            break;
        case 'u':
            if (isTailFrame) {
                setNumberField(info, L, "nups", 0);
            } else {
                populateInfoU(info, L, func);
            }
            break;
        case 'f':
            setField(info, L, "func", isTailFrame ? Value() : Value(func));
            break;
        case 'l':
            setNumberField(info, L, "currentline", isTailFrame ? -1 : currentLineForFrame(func, frame.ci));
            break;
        case 'L':
            if (!isTailFrame) {
                populateInfoL(info, L, func);
            }
            break;
        case 'n':
            if (!isTailFrame) {
                populateInfoN(info, L, ownerL, frame);
            } else {
                setStringField(info, L, "namewhat", "");
            }
            break;
        default:
            break;
        }
    }

    L->pushTable(info);
    return 1;
}

// =====================================================================
// debug.getlocal(thread|func|level, local)——获取局部变量
// =====================================================================

i32 luaDebug_getlocal(LuaState* L) {
    i32 argBase = 1;
    LuaState* ownerL = getThreadArgument(L, argBase);

    if (L->getTop() < argBase + 1) {
        L->error("bad argument to 'getlocal' (value and local index expected)");
    }

    i32 localIndex = checkInteger(L, argBase + 1, "bad argument to 'getlocal' (local index expected)");
    if (localIndex <= 0) {
        L->pushNil();
        return 1;
    }

    if (L->isFunction(argBase)) {
        Function* func = L->at(argBase).asFunction();
        const LocVar* localInfo = resolveLocalInfo(func, nullptr, localIndex, false);
        if (localInfo == nullptr || localInfo->varname == nullptr) {
            L->pushNil();
            return 1;
        }

        L->pushString(localInfo->varname);
        return 1;
    }

    i32 level = checkNonNegativeLevel(L, argBase, "bad argument to 'getlocal' (stack level expected)");

    DebugFrameRef frame;
    if (!resolveStackLevel(ownerL, level, frame)) {
        L->pushNil();
        return 1;
    }

    const LocVar* localInfo = resolveLocalInfo(frame.func, frame.ci, localIndex, true);
    if (localInfo == nullptr || localInfo->varname == nullptr) {
        usize tempSlot = 0;
        if (getTemporaryLocalSlot(ownerL, frame, localIndex, tempSlot)) {
            L->pushString(internString(L, "(*temporary)"));
            L->pushValue(ownerL->getStack().at(tempSlot));
            return 2;
        }

        L->pushNil();
        return 1;
    }

    usize absSlot = frame.ci->base + static_cast<usize>(localInfo->reg);
    if (absSlot >= ownerL->getStack().size()) {
        L->pushNil();
        return 1;
    }

    L->pushString(localInfo->varname);
    L->pushValue(ownerL->getStack().at(absSlot));
    return 2;
}

// =====================================================================
// debug.setlocal([thread,] level, local, value)——设置活动局部变量
// =====================================================================

i32 luaDebug_setlocal(LuaState* L) {
    i32 argBase = 1;
    LuaState* ownerL = getThreadArgument(L, argBase);

    if (L->getTop() < argBase + 2) {
        L->error("bad argument to 'setlocal' (stack level, local index and value expected)");
    }

    i32 level = checkNonNegativeLevel(L, argBase, "bad argument to 'setlocal' (stack level expected)");
    i32 localIndex = checkPositiveIndex(L, argBase + 1, "bad argument to 'setlocal' (positive local index expected)");

    DebugFrameRef frame;
    if (!resolveStackLevel(ownerL, level, frame)) {
        L->pushNil();
        return 1;
    }

    const LocVar* localInfo = resolveLocalInfo(frame.func, frame.ci, localIndex, true);
    if (localInfo == nullptr || localInfo->varname == nullptr) {
        usize tempSlot = 0;
        if (getTemporaryLocalSlot(ownerL, frame, localIndex, tempSlot)) {
            ownerL->getStack().at(tempSlot) = L->at(argBase + 2);
            L->pushString(internString(L, "(*temporary)"));
            return 1;
        }

        L->pushNil();
        return 1;
    }

    usize absSlot = frame.ci->base + static_cast<usize>(localInfo->reg);
    if (absSlot >= ownerL->getStack().size()) {
        L->pushNil();
        return 1;
    }

    ownerL->getStack().at(absSlot) = L->at(argBase + 2);
    L->pushString(localInfo->varname);
    return 1;
}

// =====================================================================
// debug.getmetatable(object) / debug.setmetatable(object, table|nil)——访问原始元表
// =====================================================================

i32 luaDebug_getmetatable(LuaState* L) {
    if (L->getTop() < 1) {
        L->error("debug.getmetatable: missing argument");
    }

    if (!L->getMetatable(1)) {
        L->pushNil();
    }
    return 1;
}

i32 luaDebug_setmetatable(LuaState* L) {
    if (L->getTop() < 2) {
        L->error("debug.setmetatable: expected 2 arguments");
    }

    if (!L->at(2).isNil() && !L->at(2).isTable()) {
        L->error("debug.setmetatable: metatable must be nil or table");
    }

    L->pushValue(2);
    if (!L->setMetatable(1)) {
        L->error("debug.setmetatable: cannot set metatable");
    }

    L->setTop(1);
    return 1;
}

// =====================================================================
// debug.getfenv(f) / debug.setfenv(f, table)——访问函数环境
// =====================================================================

i32 luaDebug_getfenv(LuaState* L) {
    if (L->getTop() >= 1 && L->at(1).isThread()) {
        LuaState* threadL = L->at(1).asThread()->getLuaState();
        L->pushTable(threadL->getGlobalTable());
        return 1;
    }

    return luaB_getfenv(L);
}

i32 luaDebug_setfenv(LuaState* L) {
    if (L->getTop() >= 1 && L->at(1).isThread()) {
        if (L->getTop() < 2 || !L->at(2).isTable()) {
            L->error("debug.setfenv: 'table' expected");
        }

        LuaState* threadL = L->at(1).asThread()->getLuaState();
        threadL->setGlobalTable(L->at(2).asTable());
        L->pushValue(1);
        return 1;
    }

    return luaB_setfenv(L);
}

// =====================================================================
// debug.traceback([thread,] [message [, level]])——构建调用栈回溯字符串
// =====================================================================

i32 luaDebug_traceback(LuaState* L) {
    i32 argBase = 1;
    LuaState* ownerL = getThreadArgument(L, argBase);

    const char* message = nullptr;
    if (L->getTop() >= argBase && !L->isNil(argBase)) {
        if (!L->isString(argBase)) {
            L->pushValue(L->at(argBase));
            return 1;
        }
        message = L->toString(argBase);
    }

    i32 level = (ownerL == L) ? 1 : 0;
    if (L->getTop() >= argBase + 1) {
        level = std::max(0, checkInteger(L, argBase + 1, "bad argument to 'traceback' (valid integer expected)"));
    }

    Str traceback;
    if (message != nullptr && *message != '\0') {
        traceback = std::format("{}\nstack traceback:", message);
    } else {
        traceback = "stack traceback:";
    }

    i32 startIndex = static_cast<i32>(ownerL->getCurrentCI()) - level;
    for (i32 index = startIndex; index >= 0; --index) {
        const CallInfo& ci = ownerL->getCallStack()[static_cast<usize>(index)];
        Function* func = functionFromCallInfo(ownerL, ci);
        if (func == nullptr) {
            continue;
        }

        traceback += std::format("\n{}", formatFrameLine(ownerL, ci, static_cast<usize>(index)));
        for (i32 tail = 0; tail < ci.tailcalls; ++tail) {
            traceback += std::format("\n{}", formatTailCallLine());
        }
    }

    L->pushString(internString(L, traceback));
    return 1;
}

// =====================================================================
// debug.sethook([thread,] hook, mask [, count])——安装调试钩子
// =====================================================================

i32 luaDebug_sethook(LuaState* L) {
    i32 argBase = 1;
    LuaState* ownerL = getThreadArgument(L, argBase);

    if (L->getTop() < argBase) {
        ownerL->setDebugHook(nullptr, 0, 0);
        return 0;
    }

    Function* hook = nullptr;
    if (!L->isNil(argBase)) {
        hook = checkFunctionArg(L, argBase, "bad argument to 'sethook' (function or nil expected)");
    }

    u8 mask = 0;
    i32 count = 0;
    if (hook != nullptr) {
        if (L->getTop() < argBase + 1 || !L->isString(argBase + 1)) {
            L->error("bad argument to 'sethook' (mask string expected)");
        }

        if (!parseHookMask(L->toString(argBase + 1), mask)) {
            L->error("bad argument to 'sethook' (invalid hook mask)");
        }

        if (L->getTop() >= argBase + 2) {
            count = std::max(0, checkInteger(L, argBase + 2, "bad argument to 'sethook' (valid count expected)"));
        }
    }

    ownerL->setDebugHook(hook, mask, count);
    if (hook != nullptr && (mask & HookMaskLine) != 0) {
        LuaVector<CallInfo>& frames = ownerL->getCallStack();
        for (usize i = 0; i <= ownerL->getCurrentCI() && i < frames.size(); ++i) {
            CallInfo& ci = frames[i];
            Function* currentFunc = functionFromCallInfo(ownerL, ci);
            if (currentFunc != nullptr && currentFunc->isLuaFunction()) {
                ci.hookLine = currentLineForFrame(currentFunc, &ci);
                ci.hookPc = currentPcForFrame(currentFunc, &ci);
            }
        }
    }
    return 0;
}

// =====================================================================
// debug.gethook([thread])——查询当前调试钩子
// =====================================================================

i32 luaDebug_gethook(LuaState* L) {
    i32 argBase = 1;
    LuaState* ownerL = getThreadArgument(L, argBase);
    (void)argBase;

    Function* hook = ownerL->getDebugHook();
    if (hook != nullptr) {
        L->pushFunction(hook);
    } else {
        L->pushNil();
    }

    L->pushString(internString(L, hookMaskToString(ownerL->getDebugHookMask())));
    StandardNumeric::pushDiscrete(L, ownerL->getDebugHookCount());
    return 3;
}

// =====================================================================
// debug.debug()——进入交互式调试控制台
// =====================================================================

i32 luaDebug_debug(LuaState* L) {
    L->requireSandboxCapability(SandboxCapability::Process);
    Str line;

    for (;;) {
        std::cout << "lua_debug> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }

        if (line == "cont") {
            break;
        }

        if (line.empty()) {
            continue;
        }

        try {
            runDebugCommand(L, line);
        } catch (const std::exception& e) {
            std::cerr << e.what() << std::endl;
        }
    }

    return 0;
}

// =====================================================================
// 调试库注册入口
// =====================================================================

void DebugLibModule::registerFunctions(LuaState* L) {
    if (!L) {
        return;
    }

    Table* debugTable = FunctionRegistrar::createLibTable(L, "debug");
    if (!debugTable) {
        L->error("Failed to create debug library table");
        return;
    }

    FunctionRegistrar registrar(L);
    registrar.addGlobal("getregistry", luaDebug_getregistry)
        .addGlobal("getupvalue", luaDebug_getupvalue)
        .addGlobal("setupvalue", luaDebug_setupvalue)
        .addGlobal("getinfo", luaDebug_getinfo)
        .addGlobal("getlocal", luaDebug_getlocal)
        .addGlobal("setlocal", luaDebug_setlocal)
        .addGlobal("getmetatable", luaDebug_getmetatable)
        .addGlobal("setmetatable", luaDebug_setmetatable)
        .addGlobal("getfenv", luaDebug_getfenv)
        .addGlobal("setfenv", luaDebug_setfenv)
        .addGlobal("traceback", luaDebug_traceback)
        .addGlobal("sethook", luaDebug_sethook)
        .addGlobal("gethook", luaDebug_gethook);
    if (L->getGlobalState().getSandboxPolicy().allows(SandboxCapability::Process)) {
        registrar.addGlobal("debug", luaDebug_debug);
    }
    registrar.commitToTable(debugTable);
}

void openDebugLib(LuaState* L) {
    if (!L) {
        return;
    }

    L->requireStandardLibrary("debug");
    DebugLibModule module;
    StandardLibrary::openModule(L, module);
}

namespace {

void copyApiShortSource(lua_Debug* ar, StrView source) {
    Str shortSource = makeShortSource(source);
    const usize length = std::min(shortSource.size(), static_cast<usize>(LUA_IDSIZE - 1));
    std::memcpy(ar->short_src, shortSource.data(), length);
    ar->short_src[length] = '\0';
}

void populateApiInfoS(lua_Debug* ar, Function* func) {
    if (func == nullptr) {
        ar->source = "=(tail call)";
        ar->what = "tail";
        ar->linedefined = -1;
        ar->lastlinedefined = -1;
        copyApiShortSource(ar, ar->source);
        return;
    }

    if (func->isCFunction()) {
        ar->source = "=[C]";
        ar->what = "C";
        ar->linedefined = -1;
        ar->lastlinedefined = -1;
        copyApiShortSource(ar, ar->source);
        return;
    }

    Proto* proto = func->getProto();
    ar->source = proto != nullptr && proto->getSource() != nullptr ? proto->getSource()->c_str() : "=?";
    ar->what = proto != nullptr && proto->getLineDefined() == 0 ? "main" : "Lua";
    ar->linedefined = proto != nullptr ? proto->getLineDefined() : -1;
    ar->lastlinedefined = proto != nullptr ? proto->getLastLineDefined() : -1;
    copyApiShortSource(ar, ar->source);
}

bool resolveApiRecord(LuaState* L, const lua_Debug* ar, DebugFrameRef& frame) {
    if (L == nullptr || ar == nullptr || ar->i_ci <= 0) {
        return false;
    }

    const usize index = static_cast<usize>(ar->i_ci);
    LuaVector<CallInfo>& frames = L->getCallStack();
    if (index > L->getCurrentCI() || index >= frames.size()) {
        return false;
    }

    Function* func = functionFromCallInfo(L, frames[index]);
    if (func == nullptr) {
        return false;
    }

    frame.func = func;
    frame.ci = &frames[index];
    frame.stackIndex = index;
    return true;
}

Table* createApiActiveLines(LuaState* L, Function* func) {
    if (func == nullptr || func->isCFunction() || func->getProto() == nullptr) {
        return nullptr;
    }

    Table* lines = createGCManagedTable(L);
    for (i32 line : func->getProto()->getLineInfo()) {
        if (line > 0) {
            lines->set(Value(static_cast<LuaInteger>(line)), Value(true));
        }
    }
    return lines;
}

const char* findApiLocal(LuaState* L, const DebugFrameRef& frame, i32 localNumber, usize& slot) {
    if (L == nullptr || frame.ci == nullptr || localNumber <= 0) {
        return nullptr;
    }

    if (const LocVar* local = resolveLocalInfo(frame.func, frame.ci, localNumber, true)) {
        if (local->varname == nullptr || local->reg < 0) {
            return nullptr;
        }
        slot = frame.ci->base + static_cast<usize>(local->reg);
        return slot < L->getStack().size() ? local->varname->c_str() : nullptr;
    }

    slot = frame.ci->base + static_cast<usize>(localNumber - 1);
    usize limit = L->getAbsoluteTop();
    LuaVector<CallInfo>& frames = L->getCallStack();
    if (frame.stackIndex < L->getCurrentCI() && frame.stackIndex + 1 < frames.size()) {
        limit = frames[frame.stackIndex + 1].func;
    }
    return slot < limit && slot < L->getStack().size() ? "(*temporary)" : nullptr;
}

} // namespace

int apiDebugGetStack(LuaState* L, int level, lua_Debug* ar) {
    if (L == nullptr || ar == nullptr) {
        return 0;
    }

    if (level < 0) {
        ar->i_ci = 0;
        return 1;
    }

    DebugFrameRef frame;
    StackLevelKind kind = resolveStackLevelKind(L, level, frame);
    if (kind == StackLevelKind::Invalid) {
        return 0;
    }

    ar->i_ci = kind == StackLevelKind::Tail ? 0 : static_cast<int>(frame.stackIndex);
    return 1;
}

int apiDebugGetInfo(LuaState* L, const char* what, lua_Debug* ar) {
    if (L == nullptr || what == nullptr || ar == nullptr) {
        return 0;
    }

    Function* func = nullptr;
    DebugFrameRef frame;
    bool tailFrame = false;
    if (*what == '>') {
        ++what;
        if (L->getAbsoluteTop() <= L->getCurrentCallInfo().base ||
            !L->getStack().at(L->getAbsoluteTop() - 1).isFunction()) {
            L->error("function expected by lua_getinfo");
        }
        func = L->getStack().at(L->getAbsoluteTop() - 1).asFunction();
        L->getStack().at(L->getAbsoluteTop() - 1) = Value();
        L->setAbsoluteTop(L->getAbsoluteTop() - 1);
    } else if (ar->i_ci == 0) {
        tailFrame = true;
    } else if (resolveApiRecord(L, ar, frame)) {
        func = frame.func;
    } else {
        return 0;
    }

    int status = 1;
    for (const char* option = what; *option != '\0'; ++option) {
        switch (*option) {
        case 'S':
            populateApiInfoS(ar, tailFrame ? nullptr : func);
            break;
        case 'l':
            ar->currentline = tailFrame ? -1 : currentLineForFrame(func, frame.ci);
            break;
        case 'u':
            ar->nups = tailFrame || func == nullptr ? 0 : static_cast<int>(func->getNumUpvalues());
            break;
        case 'n': {
            ar->name = nullptr;
            ar->namewhat = "";
            if (!tailFrame && frame.ci != nullptr && !(func->isLuaFunction() && frame.ci->tailcalls > 0)) {
                const char* nameWhat = nullptr;
                GCString* name = nullptr;
                if (inferFrameCallName(L, frame.stackIndex, nameWhat, name)) {
                    ar->name = name->c_str();
                    ar->namewhat = nameWhat;
                }
            }
            break;
        }
        case 'f':
        case 'L':
            break;
        default:
            status = 0;
            break;
        }
    }

    if (std::strchr(what, 'f') != nullptr) {
        if (tailFrame || func == nullptr) {
            L->pushNil();
        } else {
            L->pushFunction(func);
        }
    }
    if (std::strchr(what, 'L') != nullptr) {
        if (Table* lines = createApiActiveLines(L, tailFrame ? nullptr : func)) {
            L->pushTable(lines);
        } else {
            L->pushNil();
        }
    }
    return status;
}

const char* apiDebugGetLocal(LuaState* L, const lua_Debug* ar, int n) {
    DebugFrameRef frame;
    if (!resolveApiRecord(L, ar, frame)) {
        return nullptr;
    }

    usize slot = 0;
    const char* name = findApiLocal(L, frame, n, slot);
    if (name != nullptr) {
        L->pushValue(L->getStack().at(slot));
    }
    return name;
}

const char* apiDebugSetLocal(LuaState* L, const lua_Debug* ar, int n) {
    if (L == nullptr) {
        return nullptr;
    }

    const usize top = L->getAbsoluteTop();
    if (top <= L->getCurrentCallInfo().base) {
        return nullptr;
    }

    Value replacement = L->getStack().at(top - 1);
    DebugFrameRef frame;
    usize slot = 0;
    const char* name = resolveApiRecord(L, ar, frame) ? findApiLocal(L, frame, n, slot) : nullptr;
    if (name != nullptr) {
        L->getStack().at(slot) = replacement;
    }
    L->getStack().at(top - 1) = Value();
    L->setAbsoluteTop(top - 1);
    return name;
}

int apiDebugSetHook(LuaState* L, lua_Hook hook, int mask, int count) {
    if (L == nullptr) {
        return 0;
    }

    L->setApiDebugHook(hook, static_cast<u8>(mask), count);
    if (hook != nullptr && (mask & LUA_MASKLINE) != 0) {
        LuaVector<CallInfo>& frames = L->getCallStack();
        for (usize index = 0; index <= L->getCurrentCI() && index < frames.size(); ++index) {
            Function* func = functionFromCallInfo(L, frames[index]);
            if (func != nullptr && func->isLuaFunction()) {
                frames[index].hookLine = currentLineForFrame(func, &frames[index]);
                frames[index].hookPc = currentPcForFrame(func, &frames[index]);
            }
        }
    }
    return 1;
}

} // namespace Lua

namespace {

Lua::LuaState* debugApiState(lua_State* stateHandle) {
    Lua::LuaState* state = reinterpret_cast<Lua::LuaState*>(stateHandle);
    if (state != nullptr) {
        state->getGlobalState().requireOwnerThread();
    }
    return state;
}

} // namespace

extern "C" {

int lua_getstack(lua_State* L, int level, lua_Debug* ar) LUA_CXX_MAY_THROW {
    return Lua::apiDebugGetStack(debugApiState(L), level, ar);
}

int lua_getinfo(lua_State* L, const char* what, lua_Debug* ar) LUA_CXX_MAY_THROW {
    return Lua::apiDebugGetInfo(debugApiState(L), what, ar);
}

const char* lua_getlocal(lua_State* L, const lua_Debug* ar, int n) LUA_CXX_MAY_THROW {
    return Lua::apiDebugGetLocal(debugApiState(L), ar, n);
}

const char* lua_setlocal(lua_State* L, const lua_Debug* ar, int n) LUA_CXX_MAY_THROW {
    return Lua::apiDebugSetLocal(debugApiState(L), ar, n);
}

int lua_sethook(lua_State* L, lua_Hook func, int mask, int count) LUA_CXX_MAY_THROW {
    return Lua::apiDebugSetHook(debugApiState(L), func, mask, count);
}

lua_Hook lua_gethook(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = debugApiState(L);
    return state != nullptr ? state->getApiDebugHook() : nullptr;
}

int lua_gethookmask(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = debugApiState(L);
    return state != nullptr ? state->getDebugHookMask() : 0;
}

int lua_gethookcount(lua_State* L) LUA_CXX_MAY_THROW {
    Lua::LuaState* state = debugApiState(L);
    return state != nullptr ? state->getDebugHookCount() : 0;
}

} // extern "C"
