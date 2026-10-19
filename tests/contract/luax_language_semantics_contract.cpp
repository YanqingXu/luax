#include <luax/Runtime.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax language-semantics contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

void requireInteger(const luax::OwnedValue& value, std::int64_t expected, const std::string& label) {
    const std::int64_t* integer = value.integerIf();
    require(integer != nullptr && *integer == expected, label);
}

void requireString(const luax::OwnedValue& value, const std::string& expected, const std::string& label) {
    const std::string* string = value.stringIf();
    require(string != nullptr && *string == expected, label);
}

void requireNumber(const luax::OwnedValue& value, double expected, const std::string& label) {
    const double* number = value.numberIf();
    require(number != nullptr && *number == expected, label);
}

void verifyAssignmentEvaluation() {
    struct AssignmentCase {
        std::string_view name;
        std::string_view source;
    };
    constexpr std::array cases{
        AssignmentCase{"RHS index metamethod preserves the original destination", R"lua(
            local original = {}
            local target, key = original, "before"
            local source = setmetatable({}, {__index = function()
                target, key = {}, "after"
                return 42
            end})
            target[key] = source.value
            return original.before == 42 and target.after == nil
        )lua"},
        AssignmentCase{"later LHS call preserves an earlier destination", R"lua(
            local original = {}
            local target, key = original, "before"
            local other = {}
            local function mutate()
                target, key = {}, "after"
                return "x"
            end
            target[key], other[mutate()] = 10, 20
            return original.before == 10 and target.after == nil and other.x == 20
        )lua"},
        AssignmentCase{"index evaluation preserves its own receiver", R"lua(
            local original = {}
            local target = original
            local function mutate() target = {}; return "x" end
            target[mutate()] = 10
            return original.x == 10 and target.x == nil
        )lua"},
        AssignmentCase{"discarded RHS call preserves an earlier value", R"lua(
            local a, b = 0, 10
            local function mutate() b = 20; return 99 end
            a = b, mutate()
            return a == 10 and b == 20
        )lua"},
        AssignmentCase{"RHS arithmetic metamethod preserves the destination", R"lua(
            local original = {}
            local target, key = original, "before"
            local source = setmetatable({}, {__add = function()
                target, key = {}, "after"
                return 42
            end})
            target[key] = source + 1
            return original.before == 42 and target.after == nil
        )lua"},
        AssignmentCase{"writeback metamethod preserves an earlier destination", R"lua(
            local original = {}
            local target, key = original, "before"
            local sink = setmetatable({}, {__newindex = function()
                target, key = {}, "after"
            end})
            target[key], sink.x = 10, 20
            return original.before == 10 and target.after == nil
        )lua"},
        AssignmentCase{"discarded RHS metamethod preserves an earlier value", R"lua(
            local a, b = 0, 10
            local source = setmetatable({}, {__index = function()
                b = 20
                return 99
            end})
            a = b, source.value
            return a == 10 and b == 20
        )lua"},
        AssignmentCase{"reverse writeback preserves duplicate target semantics", R"lua(
            local a, b = 1, 2
            a, a = b, 3
            local function pair() return 4, 5 end
            local values = {}
            values.x, values.y = pair()
            return a == 2 and b == 2 and values.x == 4 and values.y == 5
        )lua"},
        AssignmentCase{"local register reuse preserves duplicate target order", R"lua(
            local a, b, c = 0, 1, 2
            a, a = b, c
            return a == 1 and b == 1 and c == 2
        )lua"},
        AssignmentCase{"local register swap exchanges both values", R"lua(
            local a, b = 1, 2
            a, b = b, a
            return a == 2 and b == 1
        )lua"},
        AssignmentCase{"local register cycle preserves each original value", R"lua(
            local a, b, c = 1, 2, 3
            a, b, c = b, c, a
            return a == 2 and b == 3 and c == 1
        )lua"},
        AssignmentCase{"local declaration evaluates discarded calls in order", R"lua(
            local trace, outer = "", 10
            local function bump(mark)
                trace = trace .. mark
                outer = outer + 1
                return 99
            end
            local value = outer, bump("a"), bump("b")
            return value == 10 and outer == 12 and trace == "ab"
        )lua"},
        AssignmentCase{"local declaration evaluates discarded index metamethod", R"lua(
            local count = 0
            local source = setmetatable({}, {__index = function()
                count = count + 1
                return 99
            end})
            local value = 7, source.x
            return value == 7 and count == 1
        )lua"},
        AssignmentCase{"local declaration propagates discarded expression failure", R"lua(
            local ok, message = pcall(function()
                local value = 7, error("discarded initializer ran")
                return value
            end)
            return not ok and string.find(message, "discarded initializer ran", 1, true) ~= nil
        )lua"},
        AssignmentCase{"local names remain outside their initializer scope", R"lua(
            local value = 3
            local function previous() return value end
            do
                local value, copied = 9, previous(), previous()
                if value ~= 9 or copied ~= 3 then return false end
            end
            return value == 3
        )lua"},
        AssignmentCase{"discarded literal reserves a valid scratch register", R"lua(
            local a, b = 1, 2
            local value = true, 9
            return value
        )lua"},
        AssignmentCase{"discarded local reserves a valid scratch register", R"lua(
            local a, b = 1, 2
            local value = true, a
            return value
        )lua"},
        AssignmentCase{"discarded index reserves a valid scratch register", R"lua(
            local a, b, source = 1, 2, {x = 3}
            local value = true, source.x
            return value
        )lua"},
        AssignmentCase{"fixed result lists expand calls and pad missing values", R"lua(
            local function pair() return 4, 5 end
            local a, b, c, d = 3, pair()
            local x, y, z = 0, 0, 0
            x, y, z = pair()
            local p, q = (pair())
            return a == 3 and b == 4 and c == 5 and d == nil
                and x == 4 and y == 5 and z == nil and p == 4 and q == nil
        )lua"},
        AssignmentCase{"fixed result lists adjust varargs and execute excess values", R"lua(
            local count = 0
            local function bump() count = count + 1; return 99 end
            local function verify(...)
                local a, b, c = ...
                local d = ..., bump()
                local x, y, z = 0, 0, 0
                x, y, z = ...
                return a == 4 and b == 5 and c == nil and d == 4
                    and x == 4 and y == 5 and z == nil
            end
            return verify(4, 5) and count == 1
        )lua"},
        AssignmentCase{"generic for evaluates excess iterators without changing retained values", R"lua(
            local count = 0
            local function bump() count = count + 1; return 99 end
            local function iterate(state, control)
                if control == 0 then return 1, state end
            end
            local sum = 0
            for index, value in iterate, 8, 0, bump() do sum = sum + index + value end
            return sum == 9 and count == 1
        )lua"},
        AssignmentCase{"closed scopes preserve shadowing and captured bindings", R"lua(
            local value, first, second = 1
            do local value = 2; first = function() return value end end
            do local value = 3; second = function() return value end end
            do local value = 4 end
            return value == 1 and first() == 2 and second() == 3
        )lua"},
    };

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "assignment runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "assignment isolate creation");
    bool passed = true;
    for (const auto& test : cases) {
        auto module = isolate->compile(test.source, "=(assignment-evaluation)");
        require(module.has_value(), std::string(test.name) + ": compilation");
        auto result = isolate->call(*module);
        const bool ok = result && result->values.size() == 1 && result->values[0].booleanIf() != nullptr &&
                        *result->values[0].booleanIf();
        if (!ok) {
            std::cerr << "Assignment regression: " << test.name;
            if (!result)
                std::cerr << ": " << result.error().message();
            std::cerr << '\n';
            passed = false;
        }
        require(isolate->unload(*module).has_value(), "assignment module unload");
    }
    require(isolate->close().has_value(), "assignment isolate close");
    require((*runtime)->shutdown().has_value(), "assignment runtime shutdown");
    require(passed, "assignment evaluation preserves destinations and values across side effects");
}

void verifyWideBlockCompilation() {
    luax::RuntimeConfig config;
    config.memory.module.hardLimitBytes = 16 * 1024 * 1024;
    auto runtime = luax::Runtime::create(std::move(config));
    require(runtime.has_value(), "wide-block runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "wide-block isolate creation");
    std::string source = "local value\n";
    for (std::size_t i = 0; i < 2000; ++i) {
        source += "value = distinct_name_" + std::to_string(i) + "\n";
    }
    source += "return value == nil\n";
    auto module = isolate->compile(source, "=(wide-block)");
    require(module.has_value(), "2,000 distinct reads compile within a 16 MiB module budget");
    auto result = isolate->call(*module);
    require(result && result->values.size() == 1 && result->values[0].booleanIf() != nullptr &&
                *result->values[0].booleanIf(),
            "wide-block execution");
    require(isolate->close().has_value(), "wide-block isolate close");
    require((*runtime)->shutdown().has_value(), "wide-block runtime shutdown");
}

void verifyExpressionDepthLimits() {
    luax::MemoryBudgetLimits limits;
    limits.hardLimitBytes = 64 * 1024 * 1024;
    auto process = luax::MemoryBudgetGroup::createProcess(limits);
    require(process.has_value(), "expression-depth process budget creation");
    auto service = (*process)->createService();
    require(service.has_value(), "expression-depth service budget creation");
    {
        luax::RuntimeConfig config;
        config.memoryBudget = *service;
        auto runtime = luax::Runtime::create(std::move(config));
        require(runtime.has_value(), "expression-depth runtime creation");
        auto isolate = (*runtime)->createIsolate();
        require(isolate.has_value(), "expression-depth isolate creation");

        std::string unary = "return ";
        std::string addition = "return 1";
        for (std::size_t i = 0; i < 30'000; ++i) {
            unary += "not ";
            addition += "+1";
        }
        unary += "false";
        const std::array<std::string_view, 2> oversized{unary, addition};
        for (const auto source : oversized) {
            auto rejected = isolate->compile(source, "=(expression-depth-limit)");
            require(!rejected, "30,000-operator expression must fail compilation");
            const auto& error = rejected.error();
            require(error.code() == luax::ErrorCode::syntax_error && error.phase() == luax::ErrorPhase::compilation,
                    "deep expression reports a compilation syntax error");
            require(error.message().find("too many syntax levels") != std::string::npos ||
                        error.message().find("AST depth limit") != std::string::npos,
                    "deep expression reports the syntax depth limit");

            auto recovered = isolate->compile("return 6 * 7", "=(expression-depth-recovery)");
            require(recovered.has_value(), "isolate compiles after a depth-limit rejection");
            auto result = isolate->call(*recovered);
            require(result && result->values.size() == 1, "isolate executes after a depth-limit rejection");
            requireInteger(result->values[0], 42, "depth-limit recovery result");
            require(isolate->unload(*recovered).has_value(), "depth-limit recovery module unload");
        }

        std::string reasonable = "return ";
        for (std::size_t i = 0; i < 63; ++i) {
            reasonable += "not ";
        }
        reasonable += "false, 1";
        for (std::size_t i = 0; i < 64; ++i) {
            reasonable += "+1";
        }
        auto module = isolate->compile(reasonable, "=(reasonable-expression-depth)");
        require(module.has_value(), "reasonable unary and addition chains compile");
        auto result = isolate->call(*module);
        require(result && result->values.size() == 2, "reasonable expression result arity");
        require(result->values[0].booleanIf() != nullptr && *result->values[0].booleanIf(),
                "reasonable unary chain result");
        requireInteger(result->values[1], 65, "reasonable addition chain result");
        require(isolate->unload(*module).has_value(), "reasonable-depth module unload");

        std::string boundary = "return 1";
        for (std::size_t i = 0; i < 198; ++i) {
            boundary += "+1";
        }
        auto boundaryModule = isolate->compile(boundary, "=(expression-depth-boundary)");
        require(boundaryModule.has_value(), "198 additions fit the 200-level AST depth boundary");
        auto boundaryResult = isolate->call(*boundaryModule);
        require(boundaryResult && boundaryResult->values.size() == 1, "depth-boundary expression result arity");
        requireInteger(boundaryResult->values[0], 199, "depth-boundary addition result");
        require(isolate->unload(*boundaryModule).has_value(), "depth-boundary module unload");
        require(isolate->close().has_value(), "expression-depth isolate close");
        require((*runtime)->shutdown().has_value(), "expression-depth runtime shutdown");
    }
    const auto released = (*process)->snapshot();
    require(released.liveBytes == 0 && released.successfulAllocations == released.deallocations,
            "expression-depth failures and recovery release all process memory");
    const auto serviceReleased = (*service)->snapshot();
    require(serviceReleased.liveBytes == 0 && serviceReleased.successfulAllocations == serviceReleased.deallocations,
            "expression-depth failures and recovery release all service memory");
}

void verifyCommonLanguageCore() {
    luax::RuntimeConfig config;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "Luax runtime creation");
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);

    auto isolate = runtime->createIsolate();
    require(isolate.has_value(), "Luax isolate creation");
    auto module = isolate->compile(R"lua(
        local function counter(start)
            local value = start
            return function(step)
                value = value + step
                return value
            end
        end

        local function rotate(first, ...)
            local second, third = ...
            return third, first, second
        end

        local function sequenceIterator(sequence, previous)
            local nextIndex = previous + 1
            if nextIndex <= #sequence then
                return nextIndex, sequence[nextIndex]
            end
        end

        function verify_common_core()
            local nextValue = counter(40)
            local r1, r2, r3 = rotate("left", "middle", "right")
            local sequence = {3, 1, 2, named = 4}
            local sum = 0
            for _, value in sequenceIterator, sequence, 0 do
                sum = sum + value
            end
            local whileValue = 0
            while whileValue < 3 do whileValue = whileValue + 1 end
            local repeatValue = 0
            repeat repeatValue = repeatValue + 2 until repeatValue == 6
            return nextValue(1), nextValue(1), r1 .. ":" .. r2 .. ":" .. r3,
                   sum, sequence.named, whileValue, repeatValue,
                   (false and "wrong") or true
        end
        return true
    )lua",
                                   "=(common-language-core)");
    require(module.has_value(), "Luax core corpus compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].booleanIf() != nullptr &&
                *initialized->values[0].booleanIf(),
            "Luax core corpus initialization");

    auto verify = isolate->findFunction(*module, "verify_common_core");
    require(verify.has_value(), "Luax core function lookup");
    auto result = isolate->call(*verify);
    require(result && result->values.size() == 8, "Luax core corpus result arity");
    requireInteger(result->values[0], 41, "Luax closure first mutation");
    requireInteger(result->values[1], 42, "Luax closure retained mutation");
    requireString(result->values[2], "right:left:middle", "Luax vararg and multiret");
    requireInteger(result->values[3], 6, "Luax generic for and table sequence");
    requireInteger(result->values[4], 4, "Luax named table field");
    requireInteger(result->values[5], 3, "Luax while loop");
    requireInteger(result->values[6], 6, "Luax repeat loop");
    require(result->values[7].booleanIf() != nullptr && *result->values[7].booleanIf(),
            "Luax short-circuit expression");

    require(isolate->close().has_value(), "Luax isolate close");
    require(runtime->shutdown().has_value(), "Luax runtime shutdown");
}

} // 命名空间

int main() {
    verifyAssignmentEvaluation();
    verifyWideBlockCompilation();
    verifyExpressionDepthLimits();
    verifyCommonLanguageCore();

    luax::RuntimeConfig config;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "runtime creation");
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);

    auto isolate = runtime->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile(R"lua(
        local function counter(start)
            local value = start
            return function(step)
                value = value + step
                return value
            end
        end

        local function rotate(first, ...)
            local second, third = ...
            return third, first, second
        end

        local function accumulate(limit)
            local total = 0
            for index = 1, limit do
                if index % 2 == 0 then total = total + index end
            end
            local cursor = 0
            repeat
                cursor = cursor + 1
                total = total + cursor
            until cursor == 3
            return total
        end

        local prototype = {
            scale = 3,
            multiply = function(self, value) return self.scale * value end,
        }
        local object = setmetatable({scale = 4}, {
            __index = prototype,
            __call = function(self, value) return self:multiply(value) + 1 end,
        })

        local values = {alpha = 2, beta = 5, gamma = 7}
        local keyed = 0
        for _, value in pairs(values) do keyed = keyed + value end

        local sequence = {3, 1, 2}
        table.sort(sequence)
        local joined = table.concat(sequence, ":")
        local replaced, replacements = string.gsub("a-b-c", "-", "/")

        local nextValue = counter(40)
        local r1, r2, r3 = rotate("left", "middle", "right")

        function verify()
            assert((false and error("short-circuit")) == false)
            assert((true or error("short-circuit")) == true)
            return nextValue(1), nextValue(1), accumulate(6), object(5), keyed,
                   r1 .. ":" .. r2 .. ":" .. r3, joined, replaced, replacements,
                   math.floor(math.sqrt(81))
        end
        return true
    )lua",
                                   "=(luax-language-semantics)");
    require(module.has_value(), "language corpus compilation");
    auto initialized = isolate->call(*module);
    if (!initialized) {
        fail("module initialization: " + initialized.error().message());
    }
    require(initialized->values.size() == 1 && initialized->values[0].booleanIf() != nullptr &&
                *initialized->values[0].booleanIf(),
            "module initialization result");

    auto verify = isolate->findFunction(*module, "verify");
    require(verify.has_value(), "language corpus function lookup");
    auto result = isolate->call(*verify);
    require(result && result->values.size() == 10, "language corpus result arity");
    requireInteger(result->values[0], 41, "closure first mutation");
    requireInteger(result->values[1], 42, "closure retained mutation");
    requireInteger(result->values[2], 18, "numeric and repeat loops");
    requireInteger(result->values[3], 21, "metatable fallback, method, and call");
    requireInteger(result->values[4], 14, "generic table iteration");
    requireString(result->values[5], "right:left:middle", "vararg and multiret assignment");
    requireString(result->values[6], "1:2:3", "table sort and concat");
    requireString(result->values[7], "a/b/c", "string pattern replacement");
    requireInteger(result->values[8], 2, "multiple standard-library results");
    requireNumber(result->values[9], 9.0, "math composition");

    require(isolate->close().has_value(), "isolate close");
    require(runtime->shutdown().has_value(), "runtime shutdown");
    std::cout << "Luax language-semantics contract passed\n";
    return 0;
}
