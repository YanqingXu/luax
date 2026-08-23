#include <luax/Runtime.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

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

void verifyLua51CoreProjection() {
    luax::RuntimeConfig config;
    config.languageProfile = luax::LanguageProfile::lua51_compat_v1;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "Lua51CompatV1 runtime creation");
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);

    auto isolate = runtime->createIsolate();
    require(isolate.has_value(), "Lua51CompatV1 isolate creation");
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

        function verify_lua51_core()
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
                                   "=(lua51-core-projection)");
    require(module.has_value(), "Lua51CompatV1 core corpus compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].booleanIf() != nullptr &&
                *initialized->values[0].booleanIf(),
            "Lua51CompatV1 core corpus initialization");

    auto verify = isolate->findFunction(*module, "verify_lua51_core");
    require(verify.has_value(), "Lua51CompatV1 core function lookup");
    auto result = isolate->call(*verify);
    require(result && result->values.size() == 8, "Lua51CompatV1 core corpus result arity");
    requireNumber(result->values[0], 41.0, "Lua51CompatV1 closure first mutation");
    requireNumber(result->values[1], 42.0, "Lua51CompatV1 closure retained mutation");
    requireString(result->values[2], "right:left:middle", "Lua51CompatV1 vararg and multiret");
    requireNumber(result->values[3], 6.0, "Lua51CompatV1 generic for and table sequence");
    requireNumber(result->values[4], 4.0, "Lua51CompatV1 named table field");
    requireNumber(result->values[5], 3.0, "Lua51CompatV1 while loop");
    requireNumber(result->values[6], 6.0, "Lua51CompatV1 repeat loop");
    require(result->values[7].booleanIf() != nullptr && *result->values[7].booleanIf(),
            "Lua51CompatV1 short-circuit expression");

    require(isolate->close().has_value(), "Lua51CompatV1 isolate close");
    require(runtime->shutdown().has_value(), "Lua51CompatV1 runtime shutdown");
}

} // namespace

int main() {
    verifyLua51CoreProjection();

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
