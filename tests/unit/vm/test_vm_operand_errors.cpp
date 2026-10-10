/** @file test_vm_operand_errors.cpp @brief 操作数错误、数值转换及计费的行为回归测试。 */

#include "../framework/test_framework.hpp"
#include "../framework/runtime_fixture.hpp"
#include "compiler/codegen/codegen.hpp"
#include "compiler/parser/parser.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "gc/root.hpp"
#include "stdlib/base_library.hpp"
#include "vm/vm.hpp"
#include "vm/vm_dispatch_strategy.hpp"

#include <string>

using namespace Lua;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "VM Operand Errors";

class OperandFixture final {
public:
    explicit OperandFixture(LanguageProfile profile = LanguageProfile::Lua51CompatV1,
                            VM::DispatchStrategy* dispatch = nullptr)
        : context(testMemoryResource()), services(context.services(dispatch)) {
        context.globalState().setLanguageProfile(profile);
        state = LuaState::create(context);
        installBaseLibrary(*state, *state->getGlobalTable());
    }

    Function* compile(StrView source) {
        Parser parser(source, services);
        auto chunk = parser.parse();
        if (!chunk) {
            throw chunk.error();
        }
        CodeGenerator codegen(services);
        Function* function = services.gc.createRoot<Function>(codegen.generate(*chunk, "operand_errors.lua"));
        function->setEnv(state->getGlobalTable());
        return function;
    }

    void execute(Function* function) {
        VM::execute(services, state.get(), function);
    }

    void run(StrView source) {
        Function* function = compile(source);
        GcRoot root = GcRoot::adopt(services.gc, function);
        execute(function);
    }

    void setString(StrView name, StrView value) {
        state->setGlobal(name, Value(context.strings().intern(value)));
    }

    EngineContext context;
    RuntimeServices services;
    UPtr<LuaState> state;
};

void testMetamethodErrorsKeepOriginalObjects(TestSuite& suite) {
    for (LanguageProfile profile : {LanguageProfile::Lua51CompatV1, LanguageProfile::YanGameStrictV1}) {
        for (VM::DispatchStrategy* dispatch : {&VM::defaultDispatchStrategy(), &VM::tableDispatchStrategy()}) {
            OperandFixture fixture(profile, dispatch);
            fixture.run(R"lua(
                local function check(operation, expected)
                    local ok, message = pcall(operation)
                    assert(not ok and message == expected)
                end
                local arithmetic = "VM: attempt to perform arithmetic on non-number values"
                local unary = "VM: attempt to perform arithmetic on a non-number value"
                local indexing = "VM: attempt to index a non-table value"
                local add = setmetatable({}, {__add = function() error(arithmetic, 0) end})
                local negate = setmetatable({}, {__unm = function() error(unary, 0) end})
                local index = setmetatable({}, {__index = function() error(indexing, 0) end})
                check(function() return add + 1 end, arithmetic)
                check(function() return -negate end, unary)
                check(function() return index.missing end, indexing)
                check(function() return index:missing() end, indexing)

                local marker = {}
                local object = setmetatable({}, {
                    __add = function() error(marker, 0) end,
                    __unm = function() error(marker, 0) end,
                    __index = function() error(marker, 0) end
                })
                check(function() return object + 1 end, marker)
                check(function() return -object end, marker)
                check(function() return object.missing end, marker)
                check(function() return object:missing() end, marker)
                return true
            )lua");
            ASSERT_TRUE(suite, fixture.state->top().isBoolean() && fixture.state->top().asBoolean(),
                        "arithmetic, unary, indexing and method errors preserve user messages and object identity");
        }
    }
}

void testNumericForUsesSharedStringConversion(TestSuite& suite) {
    for (const char* invalid : {"1e309", "1e-9999", "1x"}) {
        OperandFixture fixture;
        fixture.setString("initial", invalid);
        Function* function = fixture.compile("for i = initial, 2, 1 do end");
        GcRoot root = GcRoot::adopt(fixture.services.gc, function);
        fixture.context.executionPolicy().configure({});
        bool rejected = false;
        try {
            fixture.execute(function);
        } catch (const RuntimeError& error) {
            rejected = StrView(error.what()).find("FORPREP requires numeric values") != StrView::npos;
        }
        ASSERT_TRUE(suite, rejected, "numeric-for rejects range errors and invalid suffixes in compat strings");
        ASSERT_EQ(suite, std::char_traits<char>::length(invalid),
                  fixture.context.executionPolicy().consumedNativeWork(), "rejected loop strings are charged once");
    }

    OperandFixture fixture;
    const Str initial = " \t0x1 \n";
    fixture.setString("initial", initial);
    fixture.setString("limit", "3");
    fixture.setString("step", "1");
    Function* function = fixture.compile("sum = 0; for i = initial, limit, step do sum = sum + i end");
    GcRoot root = GcRoot::adopt(fixture.services.gc, function);
    fixture.context.executionPolicy().configure({});
    fixture.execute(function);
    ASSERT_EQ(suite, 6.0, fixture.state->getGlobal("sum").asNumber(),
              "compat numeric-for keeps whitespace and hexadecimal string conversion");
    ASSERT_EQ(suite, initial.size() + 2, fixture.context.executionPolicy().consumedNativeWork(),
              "loop controls charge exactly one parse per string");
}

void testIndexChainDiagnosesFailedValue(TestSuite& suite) {
    for (VM::DispatchStrategy* dispatch : {&VM::defaultDispatchStrategy(), &VM::tableDispatchStrategy()}) {
        OperandFixture fixture(LanguageProfile::Lua51CompatV1, dispatch);
        fixture.run(R"lua(
            local chain = setmetatable({}, {__index = false})
            local ok
            ok, get_error = pcall(function() return chain.missing end)
            assert(not ok)
            ok, method_error = pcall(function() return chain:missing() end)
            assert(not ok)
        )lua");
        for (const char* name : {"get_error", "method_error"}) {
            const Value error = fixture.state->getGlobal(name);
            ASSERT_TRUE(suite, error.isString(), "failed index chains report a diagnostic string");
            if (error.isString()) {
                ASSERT_TRUE(suite, error.asString()->view().find("a boolean value") != StrView::npos,
                            "index and method diagnostics describe the value that actually failed in __index");
            }
        }
    }
}

void testArithmeticDiagnosticsUseFailedConversion(TestSuite& suite) {
    OperandFixture fixture;
    fixture.setString("invalid", "1e309");
    Function* function = fixture.compile("local bad = invalid; local good = 2; result = bad + good");
    GcRoot root = GcRoot::adopt(fixture.services.gc, function);
    fixture.context.executionPolicy().configure({});
    bool describesLeftOperand = false;
    try {
        fixture.execute(function);
    } catch (const RuntimeError& error) {
        const StrView message(error.what());
        describesLeftOperand = message.find("bad") != StrView::npos && message.find("string") != StrView::npos;
    }
    ASSERT_TRUE(suite, describesLeftOperand, "range-rejected left string remains the diagnosed operand");
    ASSERT_EQ(suite, u64{5}, fixture.context.executionPolicy().consumedNativeWork(),
              "diagnostics reuse the first conversion result without parsing or charging again");
}

void testLongLoopStringsConsumeNativeBudget(TestSuite& suite) {
    OperandFixture fixture;
    const Str initial = Str(4096, ' ') + "1";
    fixture.setString("initial", initial);
    Function* function = fixture.compile("entered = false; for i = initial, 1, 1 do entered = true end");
    GcRoot root = GcRoot::adopt(fixture.services.gc, function);
    ExecutionPolicy::Limits limits;
    limits.nativeWorkBudget = initial.size() - 1;
    fixture.context.executionPolicy().configure(limits);
    bool stopped = false;
    try {
        fixture.execute(function);
    } catch (const RuntimeError&) {
        stopped = fixture.context.executionPolicy().snapshot().stopReason ==
                  ExecutionStopReason::NativeWorkBudgetExceeded;
    }
    ASSERT_TRUE(suite, stopped, "long numeric-for strings hit native-work limits before parsing");
    ASSERT_FALSE(suite, fixture.state->getGlobal("entered").asBoolean(), "budget rejection occurs before the loop body");
}

void testStrictProfileRejectsNumericStrings(TestSuite& suite) {
    OperandFixture fixture(LanguageProfile::YanGameStrictV1);
    fixture.run(R"lua(
        local value = "1"
        local arithmetic_ok = pcall(function() return value + 1 end)
        local unary_ok = pcall(function() return -value end)
        local loop_ok = pcall(function() for i = value, 1, 1 do end end)
        return arithmetic_ok, unary_ok, loop_ok
    )lua");
    for (i32 index = -3; index < 0; ++index) {
        const Value& result = fixture.state->at(index);
        ASSERT_TRUE(suite, result.isBoolean() && !result.asBoolean(), "strict profile keeps numeric strings uncoerced");
    }
}

} // 命名空间

void registerVMOperandErrorTests() {
    auto& registry = TestRegistry::getInstance();
    registry.registerTest(kSuiteName, "Metamethod Errors Keep Original Objects", testMetamethodErrorsKeepOriginalObjects);
    registry.registerTest(kSuiteName, "Numeric For Uses Shared String Conversion", testNumericForUsesSharedStringConversion);
    registry.registerTest(kSuiteName, "Index Chain Diagnoses Failed Value", testIndexChainDiagnosesFailedValue);
    registry.registerTest(kSuiteName, "Arithmetic Diagnostics Use Failed Conversion",
                          testArithmeticDiagnosticsUseFailedConversion);
    registry.registerTest(kSuiteName, "Long Loop Strings Consume Native Budget", testLongLoopStringsConsumeNativeBudget);
    registry.registerTest(kSuiteName, "Strict Profile Rejects Numeric Strings", testStrictProfileRejectsNumericStrings);
}
