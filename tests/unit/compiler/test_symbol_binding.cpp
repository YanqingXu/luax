/**
 * @file test_symbol_binding.cpp
 * @brief PR-8 符号绑定 单元测试
 *
 * 测试 resolve() / symbolToValue() / symbolToLValue() 的统一名字绑定通道：
 * - 局部变量解析（Local）
 * - 全局变量解析（Global）
 * - 上值解析（Upvalue）
 * - 名字遮蔽（shadowing）
 * - emitValue/emitLValue 通过 resolve() 收敛
 * - 函数表路径（table path）加载通过 resolve() 收敛
 */

#include "../framework/test_framework.hpp"
#include "compiler/lexer/lexer.hpp"
#include "compiler/parser/parser.hpp"
#include "compiler/codegen/codegen.hpp"
#include "compiler/codegen/codegen_types.hpp"
#include "bytecode/opcode.hpp"
#include "core/string_pool.hpp"
#include "core/function.hpp"
#include "lib/lib_manager.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm.hpp"

using luax::i32;
using luax::f64;
using luax::usize;
using namespace luax::core;
using namespace LuaTest;

namespace {

struct ValuePayloadSnapshot {
    ValueResult::Kind payloadKind = ValueResult::Kind::None;
    ValueResult::AccessKind payloadAccess = ValueResult::AccessKind::None;
    i32 payloadReg = -1;
    i32 payloadConstIndex = -1;
    i32 payloadAux = -1;
    bool payloadOwnsRegister = false;
};

ValuePayloadSnapshot snapshotValuePayload(const ValueResult& value) {
    return value.visit(ValueResultVisitor{
        [](const ValueResult::RegisterRef& reg) -> ValuePayloadSnapshot {
            return {ValueResult::Kind::Register, reg.access, reg.reg, -1, -1, reg.ownsRegister};
        },
        [](const ValueResult::PendingLoad& pending) -> ValuePayloadSnapshot {
            return {
                ValueResult::Kind::PendingLoad, pending.access, pending.reg, pending.constIndex, pending.aux, false};
        },
        [](const auto&) -> ValuePayloadSnapshot { return {}; },
    });
}

LuaState* createFullState() {
    LuaState* L = LuaState::newState();
    StandardLibrary::openAll(L);
    return L;
}

bool runLua(LuaState* L, const char* code) {
    try {
        Parser parser(code);
        auto parsed = parser.parse();
        if (!parsed) {
            throw parsed.error();
        }
        Chunk chunk = std::move(*parsed);
        RuntimeServices services = RuntimeServices::fromSingletons();
        CodeGenerator codegen(services);
        Proto* proto = codegen.generate(chunk, "test_symbol_binding");
        if (proto == nullptr)
            return false;

        Function* func = new Function(proto);
        L->getGlobalState().getGC().registerObject(func);
        func->setEnv(L->getGlobalTable());
        VM::execute(services, L, func);
        return true;
    } catch (...) {
        return false;
    }
}

int countOpcode(const char* code, OpCode op) {
    RuntimeServices services = RuntimeServices::fromSingletons();
    Parser parser(code);
    auto parsed = parser.parse();
    if (!parsed) {
        throw parsed.error();
    }
    Chunk chunk = std::move(*parsed);
    CodeGenerator codegen(services);
    Proto* proto = codegen.generate(chunk, "test_symbol_binding");
    if (proto == nullptr)
        return 0;

    int count = 0;
    for (usize i = 0; i < proto->getInstructionCount(); i++) {
        if (GET_OPCODE(proto->getInstruction(i)) == op) {
            count++;
        }
    }
    return count;
}

f64 getGlobalNumber(LuaState* L, const char* name) {
    Value v = L->getGlobal(name);
    return v.asNumber();
}

OwnedStr getGlobalString(LuaState* L, const char* name) {
    Value v = L->getGlobal(name);
    return OwnedStr(v.asString()->getData());
}

} // 匿名命名空间

// =============================================================================
// SymbolRef 基本结构与转换测试
// =============================================================================

void testSymbolRefDefaultInvalid(TestSuite& suite) {
    SymbolRef sym;
    ASSERT_FALSE(suite, sym.valid(), "default SymbolRef should be invalid");
    ASSERT_TRUE(suite, sym.kind == SymbolRef::Kind::None, "default kind should be None");
    ASSERT_EQ(suite, -1, sym.index, "default index should be -1");
}

void testSymbolToValueLocal(TestSuite& suite) {
    SymbolRef sym;
    sym.kind = SymbolRef::Kind::Local;
    sym.index = 3;
    sym.name = "x";
    RuntimeServices services = RuntimeServices::fromSingletons();
    CodeGenerator codegen(services);
    ValueResult vr = codegen.symbolToValue(sym);
    ValuePayloadSnapshot value = snapshotValuePayload(vr);
    ASSERT_TRUE(suite, value.payloadKind == ValueResult::Kind::Register, "Local → Register payload");
    ASSERT_TRUE(suite, value.payloadAccess == ValueResult::AccessKind::Local, "Local → Local access");
    ASSERT_EQ(suite, 3, value.payloadReg, "Local → reg should be 3");
    ASSERT_FALSE(suite, value.payloadOwnsRegister, "Local should not own register");
}

void testSymbolToValueUpvalue(TestSuite& suite) {
    SymbolRef sym;
    sym.kind = SymbolRef::Kind::Upvalue;
    sym.index = 0;
    sym.name = "x";
    RuntimeServices services = RuntimeServices::fromSingletons();
    CodeGenerator codegen(services);
    ValueResult vr = codegen.symbolToValue(sym);
    ValuePayloadSnapshot value = snapshotValuePayload(vr);
    ASSERT_TRUE(suite, value.payloadKind == ValueResult::Kind::PendingLoad, "Upvalue → PendingLoad payload");
    ASSERT_TRUE(suite, value.payloadAccess == ValueResult::AccessKind::Upvalue, "Upvalue → Upvalue access");
    ASSERT_EQ(suite, 0, value.payloadAux, "Upvalue → aux should be 0");
}

void testSymbolToValueGlobal(TestSuite& suite) {
    SymbolRef sym;
    sym.kind = SymbolRef::Kind::Global;
    sym.index = 5;
    sym.name = "print";
    RuntimeServices services = RuntimeServices::fromSingletons();
    CodeGenerator codegen(services);
    ValueResult vr = codegen.symbolToValue(sym);
    ValuePayloadSnapshot value = snapshotValuePayload(vr);
    ASSERT_TRUE(suite, value.payloadKind == ValueResult::Kind::PendingLoad, "Global → PendingLoad payload");
    ASSERT_TRUE(suite, value.payloadAccess == ValueResult::AccessKind::Global, "Global → Global access");
    ASSERT_EQ(suite, 5, value.payloadConstIndex, "Global → constIndex should be 5");
}

void testSymbolToLValueLocal(TestSuite& suite) {
    SymbolRef sym;
    sym.kind = SymbolRef::Kind::Local;
    sym.index = 2;
    RuntimeServices services = RuntimeServices::fromSingletons();
    CodeGenerator codegen(services);
    LValueRef lv = codegen.symbolToLValue(sym);
    ASSERT_TRUE(suite, lv.kind == LValueRef::Kind::Local, "LValue Local kind");
    ASSERT_EQ(suite, 2, lv.slot, "LValue Local slot is 2");
}

void testSymbolToLValueUpvalue(TestSuite& suite) {
    SymbolRef sym;
    sym.kind = SymbolRef::Kind::Upvalue;
    sym.index = 1;
    RuntimeServices services = RuntimeServices::fromSingletons();
    CodeGenerator codegen(services);
    LValueRef lv = codegen.symbolToLValue(sym);
    ASSERT_TRUE(suite, lv.kind == LValueRef::Kind::Upvalue, "LValue Upvalue kind");
    ASSERT_EQ(suite, 1, lv.slot, "LValue Upvalue slot is 1");
}

void testSymbolToLValueGlobal(TestSuite& suite) {
    SymbolRef sym;
    sym.kind = SymbolRef::Kind::Global;
    sym.index = 3;
    RuntimeServices services = RuntimeServices::fromSingletons();
    CodeGenerator codegen(services);
    LValueRef lv = codegen.symbolToLValue(sym);
    ASSERT_TRUE(suite, lv.kind == LValueRef::Kind::Global, "LValue Global kind");
    ASSERT_EQ(suite, 3, lv.slot, "LValue Global slot is 3");
}

// =============================================================================
// 字节码级验证：名字解析 → 正确指令选择
// =============================================================================

void testLocalVarReadNoGetglobal(TestSuite& suite) {
    int c = countOpcode("local x = 42\nreturn x", OpCode::GETGLOBAL);
    ASSERT_EQ(suite, 0, c, "local read should not emit GETGLOBAL");
}

void testGlobalVarReadUsesGetglobal(TestSuite& suite) {
    int c = countOpcode("return my_global", OpCode::GETGLOBAL);
    ASSERT_EQ(suite, 1, c, "global read should emit GETGLOBAL");
}

void testLocalAssignNoSetglobal(TestSuite& suite) {
    int c = countOpcode("local x\nx = 10", OpCode::SETGLOBAL);
    ASSERT_EQ(suite, 0, c, "local assign should not emit SETGLOBAL");
}

void testGlobalAssignUsesSetglobal(TestSuite& suite) {
    int c = countOpcode("g = 123", OpCode::SETGLOBAL);
    ASSERT_EQ(suite, 1, c, "global assign should emit SETGLOBAL");
}

// =============================================================================
// 运行时验证：名字解析 → 正确语义
// =============================================================================

void testLocalReadWriteRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local x = 42\n_result = x");
    ASSERT_TRUE(suite, ok, "local read/write should run");
    ASSERT_EQ(suite, 42.0, getGlobalNumber(L, "_result"), "result should be 42.0");
    delete L;
}

void testGlobalReadWriteRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "g = 99\n_result = g");
    ASSERT_TRUE(suite, ok, "global read/write should run");
    ASSERT_EQ(suite, 99.0, getGlobalNumber(L, "_result"), "result should be 99.0");
    delete L;
}

void testLocalShadowsGlobal(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "myvar = \"global\"\nlocal myvar = \"local\"\n_result = myvar");
    ASSERT_TRUE(suite, ok, "local shadow should run");
    ASSERT_TRUE(suite, getGlobalString(L, "_result") == "local", "result should be 'local'");
    delete L;
}

void testLocalInitializerUsesOuterScope(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"lua(
        local value = "outer"
        do
            local value, copy = value, value
            _result = value .. ":" .. copy
        end
    )lua");
    ASSERT_TRUE(suite, ok, "local initializer should run");
    if (!ok) {
        delete L;
        return;
    }
    ASSERT_TRUE(suite, getGlobalString(L, "_result") == "outer:outer",
                "local initializer should resolve names before new locals enter scope");
    delete L;
}

void testLocalInitializerProtectsEarlierResults(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"lua(
        local msgs = {}
        local T, print, format, assert, type =
              T, print, string.format, assert, type
        if type(print) == "function" and type(format) == "function" and type(msgs) == "table" then
            _result = "ok"
        else
            _result = "bad"
        end
    )lua");
    ASSERT_TRUE(suite, ok, "multi-local initializer should run");
    if (!ok) {
        delete L;
        return;
    }
    ASSERT_TRUE(suite, getGlobalString(L, "_result") == "ok",
                "later RHS temporaries should not overwrite earlier local initializer results");
    delete L;
}

void testUpvalueCaptureRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local outer = 10\nlocal f = function() _result = outer end\nf()");
    ASSERT_TRUE(suite, ok, "upvalue capture should run");
    ASSERT_EQ(suite, 10.0, getGlobalNumber(L, "_result"), "result should be 10.0");
    delete L;
}

void testUpvalueWritebackRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local outer = 10\n"
                        "local f = function() outer = 20 end\n"
                        "f()\n_result = outer");
    ASSERT_TRUE(suite, ok, "upvalue writeback should run");
    ASSERT_EQ(suite, 20.0, getGlobalNumber(L, "_result"), "result should be 20.0");
    delete L;
}

void testPcallPreservesOpenUpvalues(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local marker = {}\n"
                        "local n = 37\n"
                        "local ok, gotMarker, gotN = pcall(function() return marker, n end)\n"
                        "_result = (ok and gotMarker == marker and gotN == 37) and 1 or 0");
    ASSERT_TRUE(suite, ok, "pcall open-upvalue chunk should run");
    ASSERT_EQ(suite, 1.0, getGlobalNumber(L, "_result"), "pcall should preserve open upvalue stack slots");
    delete L;
}

void testPcallClosesUpvaluesOnError(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"lua(
        local b
        local function f(x)
            local a = "xuxu"
            b = function(op, y)
                if op == "set" then
                    a = x + y
                else
                    return a
                end
            end
            error("boom")
        end

        pcall(f, 4)
        _result1 = b("get")
        b("set", 10)
        _result2 = b("get")
    )lua");
    ASSERT_TRUE(suite, ok, "pcall error upvalue chunk should run");
    if (!ok) {
        delete L;
        return;
    }
    ASSERT_TRUE(suite, getGlobalString(L, "_result1") == "xuxu", "pcall should close errored frame local upvalue");
    ASSERT_EQ(suite, 14.0, getGlobalNumber(L, "_result2"), "pcall should close errored frame parameter upvalue");
    delete L;
}

void testNestedUpvalueChain(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local a = 1\n"
                        "local f1 = function()\n"
                        "  local f2 = function() _result = a end\n"
                        "  return f2\n"
                        "end\n"
                        "local f = f1()\nf()");
    ASSERT_TRUE(suite, ok, "nested upvalue chain should run");
    ASSERT_EQ(suite, 1.0, getGlobalNumber(L, "_result"), "result should be 1.0");
    delete L;
}

void testBlockExitEmitsClose(TestSuite& suite) {
    int c = countOpcode("local f\n"
                        "do\n"
                        "  local x = 41\n"
                        "  f = function() return x end\n"
                        "end\n"
                        "local y = 99\n"
                        "_result = f()",
                        OpCode::CLOSE);
    ASSERT_TRUE(suite, c >= 1, "block exit with locals should emit CLOSE");
}

void testUpvalueClosedOnBlockExitRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local f\n"
                        "do\n"
                        "  local x = 41\n"
                        "  f = function() return x end\n"
                        "end\n"
                        "local x = 99\n"
                        "_result = f()");
    ASSERT_TRUE(suite, ok, "block-exit upvalue close should run");
    ASSERT_EQ(suite, 41.0, getGlobalNumber(L, "_result"), "closed upvalue should keep pre-reuse value");
    delete L;
}

void testUpvalueClosedOnBreakRuntime(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local f\n"
                        "while true do\n"
                        "  local x = 7\n"
                        "  f = function() return x end\n"
                        "  break\n"
                        "end\n"
                        "local x = 99\n"
                        "_result = f()");
    ASSERT_TRUE(suite, ok, "break upvalue close should run");
    ASSERT_EQ(suite, 7.0, getGlobalNumber(L, "_result"), "break should close loop-local upvalue");
    delete L;
}

void testCloseUsesCurrentFrameBase(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local outer = 1\n"
                        "local readOuter = function() return outer end\n"
                        "local f\n"
                        "local function maker()\n"
                        "  do\n"
                        "    local x = 2\n"
                        "    f = function() return x end\n"
                        "  end\n"
                        "end\n"
                        "maker()\n"
                        "outer = 3\n"
                        "_result1 = readOuter()\n"
                        "_result2 = f()");
    ASSERT_TRUE(suite, ok, "frame-relative CLOSE should run");
    ASSERT_EQ(suite, 3.0, getGlobalNumber(L, "_result1"), "inner CLOSE should not close outer frame upvalue");
    ASSERT_EQ(suite, 2.0, getGlobalNumber(L, "_result2"), "inner block upvalue should still close correctly");
    delete L;
}

void testNumericForControlVariableClosurePerIteration(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"lua(
        local a = {}
        for i = 1, 3 do
            a[i] = {
                set = function(x) i = x end,
                get = function() return i end,
            }
        end

        a[1].set(10)
        _result1 = a[1].get()
        _result2 = a[2].get()
        a[2].set(20)
        _result3 = a[3].get()
    )lua");
    ASSERT_TRUE(suite, ok, "numeric for captured control chunk should run");
    ASSERT_EQ(suite, 10.0, getGlobalNumber(L, "_result1"),
              "numeric for first closure can mutate its own iteration variable");
    ASSERT_EQ(suite, 2.0, getGlobalNumber(L, "_result2"),
              "numeric for second closure keeps its own iteration variable");
    ASSERT_EQ(suite, 3.0, getGlobalNumber(L, "_result3"), "numeric for third closure is isolated from earlier writes");
    delete L;
}

void testGenericForControlVariablesClosurePerIteration(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"lua(
        local a = {}
        for i, k in pairs({"a", "b"}) do
            a[i] = {
                set = function(x, y) i = x; k = y end,
                get = function() return i, k end,
            }
        end

        a[1].set(10, 20)
        _result1, _result2 = a[2].get()
        a[2].set(30, 40)
        _result3, _result4 = a[1].get()
    )lua");
    ASSERT_TRUE(suite, ok, "generic for captured control chunk should run");
    ASSERT_EQ(suite, 2.0, getGlobalNumber(L, "_result1"), "generic for second key keeps its own iteration variable");
    ASSERT_TRUE(suite, getGlobalString(L, "_result2") == "b",
                "generic for second value keeps its own iteration variable");
    ASSERT_EQ(suite, 10.0, getGlobalNumber(L, "_result3"), "generic for first key keeps its mutation");
    ASSERT_EQ(suite, 20.0, getGlobalNumber(L, "_result4"), "generic for first value keeps its mutation");
    delete L;
}

void testRepeatUntilClosesBodyLocalsPerIteration(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, R"lua(
        local a = {}
        local i = 1
        repeat
            local x = i
            a[i] = function()
                i = x + 1
                return x
            end
        until i > 3 or a[i]() ~= x

        _result1 = i
        _result2 = a[1]()
        _result3 = a[3]()
        _result4 = i
    )lua");
    ASSERT_TRUE(suite, ok, "repeat-until captured local chunk should run");
    ASSERT_EQ(suite, 4.0, getGlobalNumber(L, "_result1"),
              "repeat-until loop should finish after condition sees body local");
    ASSERT_EQ(suite, 1.0, getGlobalNumber(L, "_result2"), "repeat-until first iteration closure keeps its body local");
    ASSERT_EQ(suite, 3.0, getGlobalNumber(L, "_result3"), "repeat-until third iteration closure keeps its body local");
    ASSERT_EQ(suite, 4.0, getGlobalNumber(L, "_result4"),
              "repeat-until later closure mutation should use closed body local");
    delete L;
}

// =============================================================================
// FunctionStmt 表路径加载 — 通过 resolve() 收敛
// =============================================================================

void testFunctionTablePathResolve(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "t = {}\nt.a = {}\nt.a.b = {}\n"
                        "function t.a.b:foo() _result = 1234 end\n"
                        "t.a.b:foo()");
    ASSERT_TRUE(suite, ok, "table path function should run");
    ASSERT_EQ(suite, 1234.0, getGlobalNumber(L, "_result"), "result should be 1234.0");
    delete L;
}

void testGlobalFunctionDefinition(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "function myGlobalFunc() _result = 5678 end\nmyGlobalFunc()");
    ASSERT_TRUE(suite, ok, "global function should run");
    ASSERT_EQ(suite, 5678.0, getGlobalNumber(L, "_result"), "result should be 5678.0");
    delete L;
}

void testLocalFunctionDefinition(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local function myLocalFunc() _result = 999 end\nmyLocalFunc()");
    ASSERT_TRUE(suite, ok, "local function should run");
    ASSERT_EQ(suite, 999.0, getGlobalNumber(L, "_result"), "result should be 999.0");
    delete L;
}

void testLocalFunctionSelfRecursion(TestSuite& suite) {
    LuaState* L = createFullState();
    bool ok = runLua(L, "local function fact(n)\n"
                        "  if n == 0 then return 1 end\n"
                        "  return n * fact(n - 1)\n"
                        "end\n"
                        "_result = fact(5)");
    ASSERT_TRUE(suite, ok, "local function self recursion should run");
    if (!ok) {
        delete L;
        return;
    }
    ASSERT_EQ(suite, 120.0, getGlobalNumber(L, "_result"), "local function body should capture its own binding");
    delete L;
}

// =============================================================================
// 注册
// =============================================================================

void registerSymbolBindingTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest("Symbol Binding (PR-8)", "SymbolRef default is None", testSymbolRefDefaultInvalid);
    registry.registerTest("Symbol Binding (PR-8)", "symbolToValue Local → Register", testSymbolToValueLocal);
    registry.registerTest("Symbol Binding (PR-8)", "symbolToValue Upvalue → PendingLoad", testSymbolToValueUpvalue);
    registry.registerTest("Symbol Binding (PR-8)", "symbolToValue Global → PendingLoad", testSymbolToValueGlobal);
    registry.registerTest("Symbol Binding (PR-8)", "symbolToLValue Local", testSymbolToLValueLocal);
    registry.registerTest("Symbol Binding (PR-8)", "symbolToLValue Upvalue", testSymbolToLValueUpvalue);
    registry.registerTest("Symbol Binding (PR-8)", "symbolToLValue Global", testSymbolToLValueGlobal);

    registry.registerTest("Symbol Binding (PR-8)", "local var read → no GETGLOBAL", testLocalVarReadNoGetglobal);
    registry.registerTest("Symbol Binding (PR-8)", "global var read → GETGLOBAL", testGlobalVarReadUsesGetglobal);
    registry.registerTest("Symbol Binding (PR-8)", "local assign → no SETGLOBAL", testLocalAssignNoSetglobal);
    registry.registerTest("Symbol Binding (PR-8)", "global assign → SETGLOBAL", testGlobalAssignUsesSetglobal);

    registry.registerTest("Symbol Binding (PR-8)", "local read/write runtime", testLocalReadWriteRuntime);
    registry.registerTest("Symbol Binding (PR-8)", "global read/write runtime", testGlobalReadWriteRuntime);
    registry.registerTest("Symbol Binding (PR-8)", "local shadows global", testLocalShadowsGlobal);
    registry.registerTest("Symbol Binding (PR-8)", "local initializer uses outer scope",
                          testLocalInitializerUsesOuterScope);
    registry.registerTest("Symbol Binding (PR-8)", "local initializer protects earlier results",
                          testLocalInitializerProtectsEarlierResults);
    registry.registerTest("Symbol Binding (PR-8)", "upvalue capture runtime", testUpvalueCaptureRuntime);
    registry.registerTest("Symbol Binding (PR-8)", "upvalue writeback runtime", testUpvalueWritebackRuntime);
    registry.registerTest("Symbol Binding (PR-8)", "pcall preserves open upvalues", testPcallPreservesOpenUpvalues);
    registry.registerTest("Symbol Binding (PR-8)", "pcall closes upvalues on error", testPcallClosesUpvaluesOnError);
    registry.registerTest("Symbol Binding (PR-8)", "nested upvalue chain", testNestedUpvalueChain);
    registry.registerTest("Symbol Binding (PR-8)", "block exit emits CLOSE", testBlockExitEmitsClose);
    registry.registerTest("Symbol Binding (PR-8)", "block exit closes upvalue", testUpvalueClosedOnBlockExitRuntime);
    registry.registerTest("Symbol Binding (PR-8)", "break closes upvalue", testUpvalueClosedOnBreakRuntime);
    registry.registerTest("Symbol Binding (PR-8)", "CLOSE uses current frame base", testCloseUsesCurrentFrameBase);
    registry.registerTest("Symbol Binding (PR-8)", "numeric for control closure per iteration",
                          testNumericForControlVariableClosurePerIteration);
    registry.registerTest("Symbol Binding (PR-8)", "generic for control closure per iteration",
                          testGenericForControlVariablesClosurePerIteration);
    registry.registerTest("Symbol Binding (PR-8)", "repeat-until body local closure per iteration",
                          testRepeatUntilClosesBodyLocalsPerIteration);

    registry.registerTest("Symbol Binding (PR-8)", "function table path resolve", testFunctionTablePathResolve);
    registry.registerTest("Symbol Binding (PR-8)", "global function definition", testGlobalFunctionDefinition);
    registry.registerTest("Symbol Binding (PR-8)", "local function definition", testLocalFunctionDefinition);
    registry.registerTest("Symbol Binding (PR-8)", "local function self recursion", testLocalFunctionSelfRecursion);
}
