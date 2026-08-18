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
#include <initializer_list>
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

Value callInteger(LuaState* state, StrView functionName, std::initializer_list<LuaInteger> arguments) {
    (void)invoke(state, "integer", functionName, [arguments](LuaState* L) {
        for (const LuaInteger value : arguments) {
            L->pushValue(Value(value));
        }
    });
    return state->top();
}

Value callIntegerFromString(LuaState* state, StrView text, Opt<LuaInteger> base = std::nullopt) {
    (void)invoke(state, "integer", "fromstring", [text, base](LuaState* L) {
        L->pushString(L->getGlobalState().getStringPool().intern(text));
        if (base) {
            L->pushValue(Value(*base));
        }
    });
    return state->top();
}

void expectInteger(TestSuite& suite, LuaState* state, StrView functionName, std::initializer_list<LuaInteger> arguments,
                   LuaInteger expected, const std::string& message) {
    const Value result = callInteger(state, functionName, arguments);
    ASSERT_TRUE(suite, result.isInteger(), message + " returns integer");
    if (result.isInteger()) {
        ASSERT_EQ(suite, expected, result.asInteger(), message);
    }
}

void expectBoolean(TestSuite& suite, LuaState* state, StrView functionName, std::initializer_list<LuaInteger> arguments,
                   bool expected, const std::string& message) {
    const Value result = callInteger(state, functionName, arguments);
    ASSERT_TRUE(suite, result.isBoolean(), message + " returns boolean");
    if (result.isBoolean()) {
        ASSERT_EQ(suite, expected, result.asBoolean(), message);
    }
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
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == std::numeric_limits<LuaInteger>::min(),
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

// Behavior cases adapted from Luau tests/conformance/integers.luau at
// 6dafc0dd9909efe534c825d1b1184644e1f7a4e4 (MIT). Luax-specific differences
// are asserted here and catalogued in docs/architecture/luau-integer-case-matrix.md.
void testLuauAdoptedConstructionAndParsing(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();

    ASSERT_EQ(suite, 1, invoke(state, "integer", "create", [](LuaState* L) { L->pushNumber(4711.0); }),
              "integer.create returns one result");
    ASSERT_TRUE(suite, state->top().isInteger() && state->top().asInteger() == 4711,
                "integer.create converts exact integral number");

    for (const LuaNumber rejected :
         {2.5, 1e30, std::numeric_limits<LuaNumber>::quiet_NaN(), std::numeric_limits<LuaNumber>::infinity(),
          -std::numeric_limits<LuaNumber>::infinity()}) {
        (void)invoke(state, "integer", "create", [rejected](LuaState* L) { L->pushNumber(rejected); });
        ASSERT_TRUE(suite, state->top().isNil(), "integer.create rejects non-exact or non-finite number");
    }

    const struct ParseCase {
        StrView text;
        Opt<LuaInteger> base;
        LuaInteger expected;
    } cases[] = {
        {"30", std::nullopt, 30},
        {"  47  ", std::nullopt, 47},
        {"+2", std::nullopt, 2},
        {"0x123", std::nullopt, 291},
        {"0X200", std::nullopt, 512},
        {"0x20000000000001", std::nullopt, 9007199254740993LL},
        {"123", LuaInteger{4}, 27},
        {"ZZZ", LuaInteger{36}, 46655},
        {"9223372036854775807", std::nullopt, std::numeric_limits<LuaInteger>::max()},
        {"-9223372036854775808", std::nullopt, std::numeric_limits<LuaInteger>::min()},
        {"100000000", LuaInteger{16}, 4294967296LL},
        {"-11", LuaInteger{2}, -3},
    };
    for (const ParseCase& test : cases) {
        const Value result = callIntegerFromString(state, test.text, test.base);
        ASSERT_TRUE(suite, result.isInteger(), "integer.fromstring adopted case returns integer");
        if (result.isInteger()) {
            ASSERT_EQ(suite, test.expected, result.asInteger(), "integer.fromstring adopted case preserves int64");
        }
    }

    for (const StrView rejected :
         {StrView("2.5"), StrView("blah"), StrView("9223372036854775808"), StrView("0xFFFFFFFFFFFFFFFF")}) {
        ASSERT_TRUE(suite, callIntegerFromString(state, rejected).isNil(),
                    "integer.fromstring rejects malformed or out-of-signed-range input");
    }
    ASSERT_TRUE(suite, callIntegerFromString(state, "-0x11", LuaInteger{10}).isNil(),
                "explicit base rejects a hexadecimal prefix");
    ASSERT_TRUE(suite, rejects([&] { (void)callIntegerFromString(state, "123", LuaInteger{0}); }),
                "explicit base zero is rejected");
    ASSERT_TRUE(suite, rejects([&] { (void)callIntegerFromString(state, "123", LuaInteger{37}); }),
                "base above 36 is rejected");
}

void testLuauAdoptedArithmeticAndOrdering(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();
    const LuaInteger minimum = std::numeric_limits<LuaInteger>::min();
    const LuaInteger maximum = std::numeric_limits<LuaInteger>::max();

    expectInteger(suite, state, "neg", {3411}, -3411, "integer.neg ordinary value");
    expectInteger(suite, state, "add", {456, 123}, 579, "integer.add ordinary values");
    expectInteger(suite, state, "sub", {999, 777}, 222, "integer.sub ordinary values");
    expectInteger(suite, state, "mul", {7, 9}, 63, "integer.mul ordinary values");
    ASSERT_TRUE(suite, faultsAs([&] { (void)callInteger(state, "neg", {minimum}); }, RuntimeFaultKind::IntegerOverflow),
                "integer.neg rejects INT64_MIN overflow instead of wrapping");
    ASSERT_TRUE(suite,
                faultsAs([&] { (void)callInteger(state, "add", {maximum, 1}); }, RuntimeFaultKind::IntegerOverflow),
                "integer.add rejects overflow instead of wrapping");
    ASSERT_TRUE(suite,
                faultsAs([&] { (void)callInteger(state, "sub", {minimum, 1}); }, RuntimeFaultKind::IntegerOverflow),
                "integer.sub rejects overflow instead of wrapping");
    ASSERT_TRUE(suite,
                faultsAs([&] { (void)callInteger(state, "mul", {maximum, 2}); }, RuntimeFaultKind::IntegerOverflow),
                "integer.mul rejects overflow instead of wrapping");

    expectInteger(suite, state, "div", {-7, 3}, -2, "integer.div truncates toward zero");
    expectInteger(suite, state, "idiv", {-7, 3}, -3, "integer.idiv floors");
    expectInteger(suite, state, "rem", {-7, 3}, -1, "integer.rem follows truncated division");
    expectInteger(suite, state, "mod", {-7, 3}, 2, "integer.mod follows floor division");
    expectInteger(suite, state, "mod", {7, -3}, -2, "integer.mod follows divisor sign");
    expectInteger(suite, state, "rem", {minimum, -1}, 0, "integer.rem handles minimum divided by minus one");
    expectInteger(suite, state, "mod", {minimum, -1}, 0, "integer.mod handles minimum divided by minus one");
    ASSERT_TRUE(suite, faultsAs([&] { (void)callInteger(state, "div", {5, 0}); }, RuntimeFaultKind::DivisionByZero),
                "integer.div rejects zero divisor");
    ASSERT_TRUE(suite,
                faultsAs([&] { (void)callInteger(state, "idiv", {minimum, -1}); }, RuntimeFaultKind::IntegerOverflow),
                "integer.idiv rejects signed division overflow");

    expectInteger(suite, state, "udiv", {-1, 2}, maximum, "integer.udiv interprets unsigned bit patterns");
    expectInteger(suite, state, "urem", {-1, 2}, 1, "integer.urem interprets unsigned bit patterns");
    expectInteger(suite, state, "min", {17, 12, 48, 13, -2}, -2, "integer.min folds all arguments");
    expectInteger(suite, state, "max", {17, 12, 48, 13, 94}, 94, "integer.max folds all arguments");
    expectInteger(suite, state, "clamp", {3, 6, 18}, 6, "integer.clamp raises low value");
    expectInteger(suite, state, "clamp", {47, 6, 18}, 18, "integer.clamp lowers high value");
    ASSERT_TRUE(suite, rejects([&] { (void)callInteger(state, "clamp", {10, 20, 5}); }),
                "integer.clamp rejects reversed bounds");

    expectBoolean(suite, state, "lt", {3, 4}, true, "integer.lt signed order");
    expectBoolean(suite, state, "le", {4, 4}, true, "integer.le signed equality");
    expectBoolean(suite, state, "gt", {4, 5}, false, "integer.gt signed order");
    expectBoolean(suite, state, "ge", {4, 4}, true, "integer.ge signed equality");
    expectBoolean(suite, state, "ult", {5, -3}, true, "integer.ult unsigned order");
    expectBoolean(suite, state, "ugt", {-3, 5}, true, "integer.ugt unsigned order");
}

void testLuauAdoptedBitPatternOperations(TestSuite& suite) {
    StrictLibraries fixture;
    LuaState* state = fixture.state();
    const LuaInteger minimum = std::numeric_limits<LuaInteger>::min();

    expectInteger(suite, state, "band", {}, -1, "integer.band empty identity");
    expectInteger(suite, state, "bor", {}, 0, "integer.bor empty identity");
    expectInteger(suite, state, "bxor", {}, 0, "integer.bxor empty identity");
    expectInteger(suite, state, "band", {65535, 255, 192}, 192, "integer.band variadic fold");
    expectInteger(suite, state, "bor", {1, 2, 4, 8, 13}, 15, "integer.bor variadic fold");
    expectInteger(suite, state, "bxor", {255, 252, 1, 12}, 14, "integer.bxor variadic fold");
    expectInteger(suite, state, "bnot", {10000}, -10001, "integer.bnot full-width pattern");
    expectBoolean(suite, state, "btest", {}, true, "integer.btest empty identity");
    expectBoolean(suite, state, "btest", {0xAAAA, 0x5555}, false, "integer.btest disjoint masks");

    expectInteger(suite, state, "lshift", {1, 8}, 256, "integer.lshift ordinary count");
    expectInteger(suite, state, "lshift", {256, -7}, 2, "integer.lshift negative count reverses direction");
    expectInteger(suite, state, "lshift", {1, 64}, 0, "integer.lshift width count clears value");
    expectInteger(suite, state, "rshift", {512, -2}, 2048, "integer.rshift negative count reverses direction");
    expectInteger(suite, state, "arshift", {-256, 64}, -1, "integer.arshift extends sign past width");
    expectInteger(suite, state, "arshift", {-1, -3}, -8, "integer.arshift negative count shifts left");
    expectInteger(suite, state, "lrotate", {0x6003000000000000LL, 4}, 0x0030000000000006LL,
                  "integer.lrotate wraps high bits");
    expectInteger(suite, state, "lrotate", {1, minimum}, 1, "integer.lrotate normalizes INT64_MIN count");
    expectInteger(suite, state, "rrotate", {std::numeric_limits<LuaInteger>::max(), 63}, -2,
                  "integer.rrotate wraps low bits");

    expectInteger(suite, state, "extract", {0xBADBEEF, 16, 12}, 0xBAD, "integer.extract selected field");
    expectInteger(suite, state, "extract", {-1, 0, 64}, -1, "integer.extract full-width field");
    expectInteger(suite, state, "replace", {0xBADBEEF, 0x500D, 16, 16}, 0x500DBEEF, "integer.replace selected field");
    expectInteger(suite, state, "replace", {0xBADBEEF, 0x123, 0, 64}, 0x123, "integer.replace full-width field");
    ASSERT_TRUE(suite, rejects([&] { (void)callInteger(state, "extract", {0xBADBEEF, -1}); }),
                "integer.extract rejects negative first bit");
    ASSERT_TRUE(suite, rejects([&] { (void)callInteger(state, "replace", {1, 2, 40, 50}); }),
                "integer.replace rejects field beyond width");

    expectInteger(suite, state, "countrz", {0}, 64, "integer.countrz zero width");
    expectInteger(suite, state, "countrz", {0x200000}, 21, "integer.countrz set bit");
    expectInteger(suite, state, "countlz", {0}, 64, "integer.countlz zero width");
    expectInteger(suite, state, "countlz", {0x200000}, 42, "integer.countlz set bit");
    expectInteger(suite, state, "byteswap", {0x1122334455667748LL}, 0x4877665544332211LL,
                  "integer.byteswap reverses bytes");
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
    registry.registerTest(kSuiteName, "Luau adopted construction and parsing", testLuauAdoptedConstructionAndParsing);
    registry.registerTest(kSuiteName, "Luau adopted arithmetic and ordering", testLuauAdoptedArithmeticAndOrdering);
    registry.registerTest(kSuiteName, "Luau adopted bit-pattern operations", testLuauAdoptedBitPatternOperations);
    registry.registerTest(kSuiteName, "bit32 strict integer contract", testBit32RequiresIntegerAndReturnsInteger);
}
