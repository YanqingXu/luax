#include "../framework/test_framework.hpp"

#include "core/function.hpp"
#include "debug/value_serializer.hpp"
#include "lib/baselib.hpp"
#include "lib/bitlib.hpp"
#include "lib/debuglib.hpp"
#include "lib/intlib.hpp"
#include "lib/mathlib.hpp"
#include "lib/stringlib.hpp"
#include "lib/tablelib.hpp"
#include "runtime/language_profile.hpp"
#include "vm/state/lua_state.hpp"

#include <functional>
#include <limits>
#include <string>

using namespace Lua;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "Integer Standard Libraries";

class StrictLibraries {
public:
    StrictLibraries() : state_(LuaState::newIsolatedState()) {
        state_->getGlobalState().setLanguageProfile(LanguageProfile::YanGameStrictV1);
        openBaseLib(state_.get());
        openMathLib(state_.get());
        openStringLib(state_.get());
        openTableLib(state_.get());
        openDebugLib(state_.get());
        openIntegerLib(state_.get());
        openBit32Lib(state_.get());
    }

    LuaState* state() const noexcept {
        return state_.get();
    }

    void reset() const {
        state_->getStack().clear();
        state_->setAbsoluteTop(0);
    }

private:
    UPtr<LuaState> state_;
};

Value field(LuaState* state, const Value& table, StrView name) {
    if (!table.isTable()) {
        return Value();
    }
    return table.asTable()->get(Value(state->getGlobalState().getStringPool().intern(name)));
}

i32 invoke(LuaState* state, StrView tableName, StrView functionName, const std::function<void(LuaState*)>& arguments) {
    Value function = field(state, state->getGlobal(tableName), functionName);
    if (!function.isFunction() || !function.asFunction()->isCFunction()) {
        throw std::runtime_error("missing integer standard-library function");
    }
    state->getStack().clear();
    state->setAbsoluteTop(0);
    arguments(state);
    return function.asFunction()->getCFunction()(state);
}

i32 invokeGlobal(LuaState* state, StrView functionName, const std::function<void(LuaState*)>& arguments) {
    Value function = state->getGlobal(functionName);
    if (!function.isFunction() || !function.asFunction()->isCFunction()) {
        throw std::runtime_error("missing base function");
    }
    state->getStack().clear();
    state->setAbsoluteTop(0);
    arguments(state);
    return function.asFunction()->getCFunction()(state);
}

bool faultsAs(const std::function<void()>& operation, RuntimeFaultKind expected) {
    try {
        operation();
    } catch (const RuntimeError& error) {
        return error.kind() == expected;
    }
    return false;
}

bool rejects(const std::function<void()>& operation) {
    try {
        operation();
    } catch (const LuaError&) {
        return true;
    }
    return false;
}

void testBaseAndDebugFormattingPreserveInteger(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();
    constexpr LuaInteger exact = 9007199254740993LL;

    ASSERT_EQ(suite, 1, invokeGlobal(state, "type", [exact](LuaState* L) { L->pushValue(Value(exact)); }),
              "strict type returns one result");
    ASSERT_TRUE(suite, state->top().isString() && state->top().asString()->view() == "integer",
                "strict type distinguishes integer from number");

    ASSERT_EQ(suite, 1, invokeGlobal(state, "tostring", [exact](LuaState* L) { L->pushValue(Value(exact)); }),
              "tostring accepts integer");
    ASSERT_TRUE(suite, state->top().isString() && state->top().asString()->view() == "9007199254740993",
                "tostring formats integer without binary64");

    ASSERT_EQ(suite, 1,
              invokeGlobal(state, "tonumber",
                           [](LuaState* L) {
                               L->pushString(L->getGlobalState().getStringPool().intern("9223372036854775807"));
                           }),
              "strict tonumber parses integer text");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == std::numeric_limits<LuaInteger>::max(),
                "strict tonumber keeps INT64_MAX exact");

    ASSERT_EQ(suite, 1,
              invokeGlobal(
                  state, "tonumber",
                  [](LuaState* L) { L->pushString(L->getGlobalState().getStringPool().intern("0x20000000000001")); }),
              "strict tonumber parses hexadecimal integer text");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == exact,
                "strict hexadecimal tonumber bypasses binary64");

    ASSERT_EQ(suite, 1,
              invokeGlobal(state, "tonumber",
                           [](LuaState* L) {
                               L->pushString(L->getGlobalState().getStringPool().intern("-0x8000000000000000"));
                           }),
              "strict tonumber parses signed hexadecimal integer text");
    ASSERT_TRUE(suite,
                state->top().isInteger() && state->top().asInteger() == std::numeric_limits<LuaInteger>::min(),
                "strict hexadecimal tonumber preserves INT64_MIN");

    ASSERT_EQ(suite, std::string("9007199254740993"), Trace::serializeValue(Value(exact)),
              "trace JSON serializes integer digits exactly");
    ASSERT_EQ(suite, std::to_string(std::numeric_limits<LuaInteger>::min()),
              Value(std::numeric_limits<LuaInteger>::min()).toString(), "debug Value formatter preserves INT64_MIN");
}

void testTaggedScalarLibraryBoundary(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();
    const TaggedScalar tagged{TypeTag{17, 3}, std::numeric_limits<u64>::max()};

    ASSERT_EQ(suite, 1, invokeGlobal(state, "type", [tagged](LuaState* L) { L->pushValue(Value(tagged)); }),
              "type accepts TaggedScalar");
    ASSERT_TRUE(suite, state->top().isString() && state->top().asString()->view() == "tagged_scalar",
                "type exposes only the restricted TaggedScalar script type");

    ASSERT_EQ(suite, 1, invokeGlobal(state, "tostring", [tagged](LuaState* L) { L->pushValue(Value(tagged)); }),
              "tostring accepts TaggedScalar");
    ASSERT_TRUE(suite,
                state->top().isString() && state->top().asString()->view() == "tagged_scalar<17@3>:0xffffffffffffffff",
                "tostring preserves the versioned tag and all uint64 bits");

    ASSERT_EQ(suite, 1, invokeGlobal(state, "tonumber", [tagged](LuaState* L) { L->pushValue(Value(tagged)); }),
              "tonumber handles TaggedScalar without conversion");
    ASSERT_TRUE(suite, state->top().isNil(), "tonumber cannot erase TaggedScalar identity");

    ASSERT_EQ(suite, std::string("{\"type_tag\":{\"id\":17,\"version\":3},\"bits\":\"0xffffffffffffffff\"}"),
              Trace::serializeValue(Value(tagged)), "trace JSON preserves TaggedScalar structure and bits");

    Table* metatable = state->getGlobalState().getGC().create<Table>();
    ASSERT_TRUE(suite, rejects([&] {
                    (void)invoke(state, "debug", "setmetatable", [tagged, metatable](LuaState* L) {
                        L->pushValue(Value(tagged));
                        L->pushTable(metatable);
                    });
                }),
                "debug.setmetatable cannot inject operations into TaggedScalar");
}

void testMathIntegerPaths(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();
    constexpr LuaInteger exact = 9007199254740993LL;

    ASSERT_EQ(suite, 1, invoke(state, "math", "abs", [](LuaState* L) { L->pushValue(Value(LuaInteger{-7})); }),
              "math.abs returns one integer");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == 7, "math.abs preserves integer type");
    ASSERT_TRUE(suite,
                faultsAs(
                    [&] {
                        (void)invoke(state, "math", "abs",
                                     [](LuaState* L) { L->pushValue(Value(std::numeric_limits<LuaInteger>::min())); });
                    },
                    RuntimeFaultKind::IntegerOverflow),
                "math.abs reports structured INT64_MIN overflow");

    ASSERT_EQ(suite, 1,
              invoke(state, "math", "max",
                     [exact](LuaState* L) {
                         L->pushNumber(9007199254740992.0);
                         L->pushValue(Value(exact));
                     }),
              "math.max compares mixed exact values");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == exact,
                "math.max returns the winning integer without narrowing");

    ASSERT_EQ(suite, 1,
              invoke(state, "math", "mod",
                     [](LuaState* L) {
                         L->pushValue(Value(LuaInteger{-4}));
                         L->pushValue(Value(LuaInteger{3}));
                     }),
              "math.mod accepts integer arguments");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == 2,
                "math.mod uses exact floor remainder");

    ASSERT_TRUE(
        suite,
        faultsAs([&] { (void)invoke(state, "math", "sin", [exact](LuaState* L) { L->pushValue(Value(exact)); }); },
                 RuntimeFaultKind::PrecisionLoss),
        "transcendental math rejects lossy integer to number conversion");
    ASSERT_TRUE(suite, rejects([&] {
                    (void)invoke(state, "math", "sin",
                                 [](LuaState* L) { L->pushString(L->getGlobalState().getStringPool().intern("1")); });
                }),
                "strict math rejects implicit numeric strings");

    ASSERT_EQ(suite, 1,
              invoke(state, "math", "random",
                     [](LuaState* L) {
                         L->pushValue(Value(LuaInteger{9007199254740993LL}));
                         L->pushValue(Value(LuaInteger{9007199254740993LL}));
                     }),
              "math.random supports exact int64 singleton ranges");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == exact,
                "math.random returns an exact integer");
}

void testStringAndTableIntegerPaths(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();
    constexpr LuaInteger exact = 9007199254740993LL;

    ASSERT_EQ(suite, 1,
              invoke(state, "string", "format",
                     [](LuaState* L) {
                         L->pushString(L->getGlobalState().getStringPool().intern("%d/%x"));
                         L->pushValue(Value(std::numeric_limits<LuaInteger>::max()));
                         L->pushValue(Value(LuaInteger{-1}));
                     }),
              "string.format accepts full-width integers");
    ASSERT_TRUE(suite,
                state->top().isString() && state->top().asString()->view() == "9223372036854775807/ffffffffffffffff",
                "string.format does not narrow integer formats to 32 bits");

    ASSERT_TRUE(suite,
                faultsAs(
                    [&] {
                        (void)invoke(state, "string", "format", [exact](LuaState* L) {
                            L->pushString(L->getGlobalState().getStringPool().intern("%f"));
                            L->pushValue(Value(exact));
                        });
                    },
                    RuntimeFaultKind::PrecisionLoss),
                "floating string formats reject lossy integer conversion");
    ASSERT_TRUE(suite, rejects([&] {
                    (void)invoke(state, "string", "sub", [](LuaState* L) {
                        L->pushString(L->getGlobalState().getStringPool().intern("abc"));
                        L->pushNumber(1.5);
                    });
                }),
                "strict string indices reject fractional numbers");

    Table* concat = state->getGlobalState().getGC().create<Table>();
    concat->set(Value(LuaInteger{1}), Value(exact));
    ASSERT_EQ(suite, 1,
              invoke(state, "table", "concat",
                     [=](LuaState* L) {
                         L->pushTable(concat);
                         L->pushString(L->getGlobalState().getStringPool().intern(""));
                         L->pushValue(Value(LuaInteger{1}));
                         L->pushValue(Value(LuaInteger{1}));
                     }),
              "table.concat accepts integer elements and bounds");
    ASSERT_TRUE(suite, state->top().isString() && state->top().asString()->view() == "9007199254740993",
                "table.concat formats integer exactly");

    Table* indexed = state->getGlobalState().getGC().create<Table>();
    indexed->set(Value(exact), Value(true));
    ASSERT_EQ(suite, 1, invoke(state, "table", "maxn", [=](LuaState* L) { L->pushTable(indexed); }),
              "table.maxn returns one result");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == exact,
                "table.maxn preserves an exact integer key");

    ASSERT_EQ(suite, 1,
              invoke(state, "table", "pack",
                     [](LuaState* L) {
                         L->pushValue(Value(LuaInteger{1}));
                         L->pushValue(Value(LuaInteger{2}));
                     }),
              "table.pack returns one table");
    Value count = field(state, state->top(), "n");
    ASSERT_TRUE(suite, count.isInteger() && count.asInteger() == 2, "table.pack.n is a strict integer");
}

void testIntegerLibraryCheckedArithmeticAndBits(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();

    ASSERT_EQ(
        suite, 1,
        invoke(state, "integer", "fromstring",
               [](LuaState* L) { L->pushString(L->getGlobalState().getStringPool().intern("-9223372036854775808")); }),
        "integer.fromstring returns one result");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == std::numeric_limits<LuaInteger>::min(),
                "integer.fromstring parses INT64_MIN exactly");

    ASSERT_TRUE(suite,
                faultsAs(
                    [&] {
                        (void)invoke(state, "integer", "add", [](LuaState* L) {
                            L->pushValue(Value(std::numeric_limits<LuaInteger>::max()));
                            L->pushValue(Value(LuaInteger{1}));
                        });
                    },
                    RuntimeFaultKind::IntegerOverflow),
                "integer.add uses checked overflow");
    ASSERT_TRUE(suite,
                faultsAs(
                    [&] {
                        (void)invoke(state, "integer", "tonumber",
                                     [](LuaState* L) { L->pushValue(Value(LuaInteger{9007199254740993LL})); });
                    },
                    RuntimeFaultKind::PrecisionLoss),
                "integer.tonumber rejects lossy conversion");

    ASSERT_EQ(suite, 1,
              invoke(state, "integer", "idiv",
                     [](LuaState* L) {
                         L->pushValue(Value(LuaInteger{-4}));
                         L->pushValue(Value(LuaInteger{3}));
                     }),
              "integer.idiv returns one value");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == -2, "integer.idiv uses floor division");

    ASSERT_EQ(suite, 1,
              invoke(state, "integer", "extract",
                     [](LuaState* L) {
                         L->pushValue(Value(LuaInteger{-1}));
                         L->pushValue(Value(LuaInteger{60}));
                         L->pushValue(Value(LuaInteger{4}));
                     }),
              "integer.extract returns one value");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == 15,
                "integer.extract uses the exact 64-bit pattern");

    ASSERT_EQ(suite, 1,
              invoke(state, "integer", "byteswap",
                     [](LuaState* L) { L->pushValue(Value(LuaInteger{0x0102030405060708LL})); }),
              "integer.byteswap returns one value");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == 0x0807060504030201LL,
                "integer.byteswap is deterministic");
}

void testBit32RequiresIntegerAndReturnsInteger(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();

    ASSERT_EQ(suite, 1, invoke(state, "bit32", "bnot", [](LuaState* L) { L->pushValue(Value(LuaInteger{0})); }),
              "bit32.bnot returns one value");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == 4294967295LL,
                "bit32.bnot returns a non-negative 32-bit integer");

    ASSERT_EQ(suite, 1,
              invoke(state, "bit32", "arshift",
                     [](LuaState* L) {
                         L->pushValue(Value(LuaInteger{0x80000000LL}));
                         L->pushValue(Value(LuaInteger{31}));
                     }),
              "bit32.arshift returns one value");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == 4294967295LL,
                "bit32.arshift fills the sign bits without signed-shift UB");

    ASSERT_EQ(suite, 1,
              invoke(state, "bit32", "replace",
                     [](LuaState* L) {
                         L->pushValue(Value(LuaInteger{0}));
                         L->pushValue(Value(LuaInteger{15}));
                         L->pushValue(Value(LuaInteger{8}));
                         L->pushValue(Value(LuaInteger{4}));
                     }),
              "bit32.replace returns one value");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == 0xF00,
                "bit32.replace changes only the selected field");

    ASSERT_TRUE(suite, rejects([&] { (void)invoke(state, "bit32", "band", [](LuaState* L) { L->pushNumber(1.0); }); }),
                "bit32 rejects number alternatives even when integral");
}

} // namespace

void registerIntegerLibTests() {
    auto& registry = TestRegistry::getInstance();
    registry.registerTest(kSuiteName, "base and debug formatting", testBaseAndDebugFormattingPreserveInteger);
    registry.registerTest(kSuiteName, "tagged scalar library boundary", testTaggedScalarLibraryBoundary);
    registry.registerTest(kSuiteName, "math integer paths", testMathIntegerPaths);
    registry.registerTest(kSuiteName, "string and table integer paths", testStringAndTableIntegerPaths);
    registry.registerTest(kSuiteName, "integer checked arithmetic and bits",
                          testIntegerLibraryCheckedArithmeticAndBits);
    registry.registerTest(kSuiteName, "bit32 strict integer contract", testBit32RequiresIntegerAndReturnsInteger);
}
