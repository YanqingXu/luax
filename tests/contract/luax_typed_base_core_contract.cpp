#include <luax/Runtime.hpp>

#include <cstdlib>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax typed base core contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

luax::FunctionHandle find(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), std::string(name) + " lookup");
    return *function;
}

void requireInteger(const luax::OwnedValue& value, std::int64_t expected, const std::string& context) {
    require(value.integerIf() != nullptr && *value.integerIf() == expected, context);
}

void requireString(const luax::OwnedValue& value, std::string_view expected, const std::string& context) {
    require(value.stringIf() != nullptr && *value.stringIf() == expected, context);
}

void requireBoolean(const luax::OwnedValue& value, bool expected, const std::string& context) {
    require(value.booleanIf() != nullptr && *value.booleanIf() == expected, context);
}

void requireRuntimeError(const luax::Result<luax::CallResult>& result, const std::string& context) {
    require(!result && result.error().code() == luax::ErrorCode::runtime_error, context);
}

void verifyStrictCore() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "strict runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "strict isolate creation");
    auto module = isolate->compile(R"lua(
        function value_ops()
            return type(nil), type(true), type(1.5), type(1), type('text'), type({}),
                type(function() end), tonumber('9223372036854775807'), tonumber('1.25'),
                tonumber('ff', 16), tonumber('not-a-number'), tonumber(7),
                select('#', 10, nil, 30), rawequal(1, 1.0), assert('ok', 42)
        end
        function table_ops()
            local t = {}
            local returned = rawset(t, 'answer', 42)
            local meta = { __metatable = 'sealed' }
            local same = setmetatable(t, meta) == t
            local key, value = next({ [4] = 8 })
            local pair_sum = 0
            for _, item in pairs({ first = 2, second = 3 }) do pair_sum = pair_sum + item end
            local index_sum, item_sum = 0, 0
            for index, item in ipairs({ 4, 5, nil, 7 }) do
                index_sum, item_sum = index_sum + index, item_sum + item
            end
            return returned == t, rawget(t, 'answer'), same, getmetatable(t), key, value,
                pair_sum, index_sum, item_sum
        end
        function range_ops()
            local a, b, c = unpack({ 11, nil, 33 }, 1, 3)
            local x, y = select(-2, 7, 8, 9)
            return a, b, c, x, y
        end
        function globals() return _G.type == type, _VERSION end
        function tostring_ops()
            local custom = setmetatable({}, { __tostring = function(value) return 'custom-value' end })
            return tostring(nil), tostring(true), tostring(-9223372036854775807 - 1), tostring(1.25),
                tostring('identity'), tostring(custom), tostring({}), tostring(function() end)
        end
        function protected_ops()
            local ok, a, b, c = pcall(function(value) return value, nil, 3 end, 7)
            local failed, message = pcall(function() error('raw failure', 0) end)
            local handled, transformed = xpcall(
                function() error('source failure', 0) end,
                function(value) return 'handled:' .. value end)
            local callable = setmetatable({}, { __call = function(self, value) return value + 1 end })
            local callable_ok, callable_value = pcall(callable, 9)
            local nested_ok, inner_ok, inner_value = pcall(function()
                return pcall(function() return 11 end)
            end)
            return ok, a, b, c, failed, message, handled, transformed,
                callable_ok, callable_value, nested_ok, inner_ok, inner_value
        end
        function error_ops()
            local marker = {}
            local object_ok, object_error = pcall(function() error(marker, 0) end)
            local raw_ok, raw_message = pcall(function() error('unlocated marker', 0) end)
            local located_ok, located_message = pcall(function() error('located marker', 1) end)
            local function level_two_outer()
                local function level_two_inner() error('level two marker', 2) end
                local value = level_two_inner()
                return value
            end
            local level_two_ok, level_two_message = pcall(level_two_outer)
            local handler_ok, handler_error = xpcall(
                function() error('original marker', 0) end,
                function() error('handler marker', 0) end)
            local ignored_ok, ignored_value = xpcall(
                function(value) return value == nil end,
                function(value) return value end,
                99)
            local side_effect = 0
            local side_ok = pcall(function() side_effect = 17 error('side marker', 0) end)
            return object_ok, object_error == marker, raw_ok, raw_message,
                located_ok, located_message, level_two_ok, level_two_message, handler_ok, handler_error,
                ignored_ok, ignored_value, side_ok, side_effect
        end
        function tostring_failure_ops()
            local marker = {}
            local object_ok, object_error = pcall(function()
                return tostring(setmetatable({}, { __tostring = function() error(marker, 0) end }))
            end)
            local type_ok, type_error = pcall(function()
                return tostring(setmetatable({}, { __tostring = function() return 42 end }))
            end)
            return object_ok, object_error == marker, type_ok, type_error
        end
        function rollback_stress()
            for index = 1, 100 do
                local ok = pcall(function() error('expected', 0) end)
                if ok then return false end
            end
            local ok, value = pcall(function() return 23 end)
            return ok, value
        end
        function bad_assert() return assert(false, 'base assertion marker') end
        function missing_type() return type() end
        function bad_base() return tonumber('1', 1) end
        function bad_rawget() return rawget(1, 'key') end
        function bad_rawset_key() return rawset({}, nil, 1) end
        function bad_next() return next({}, 'missing') end
        function bad_select() return select(0, 1, 2) end
        function protected_metatable()
            local value = setmetatable({}, { __metatable = 'sealed' })
            return setmetatable(value, {})
        end
        function remove_services() type, tostring, pcall, xpcall = nil, nil, nil, nil return type, tostring, pcall, xpcall end
        return true
    )lua",
                                   "=(typed-base-core)");
    require(module.has_value(), "strict module compilation");
    require(isolate->call(*module).has_value(), "strict module initialization");

    auto values = isolate->call(find(*isolate, *module, "value_ops"));
    require(values && values->values.size() == 16, "value core result count");
    constexpr std::string_view expectedTypes[]{"nil", "boolean", "number", "integer", "string", "table", "function"};
    for (std::size_t index = 0; index < std::size(expectedTypes); ++index) {
        requireString(values->values[index], expectedTypes[index], "type result " + std::to_string(index));
    }
    requireInteger(values->values[7], 9223372036854775807LL, "tonumber exact integer");
    require(values->values[8].numberIf() != nullptr && *values->values[8].numberIf() == 1.25,
            "tonumber fractional number");
    requireInteger(values->values[9], 255, "tonumber explicit base");
    require(values->values[10].kind() == luax::ValueKind::nil, "tonumber invalid returns nil");
    requireInteger(values->values[11], 7, "tonumber preserves integer");
    requireInteger(values->values[12], 3, "select count is integer");
    requireBoolean(values->values[13], true, "rawequal exact mixed numeric equality");
    requireString(values->values[14], "ok", "assert first result");
    requireInteger(values->values[15], 42, "assert preserves remaining results");

    auto tables = isolate->call(find(*isolate, *module, "table_ops"));
    require(tables && tables->values.size() == 9, "table core result count");
    requireBoolean(tables->values[0], true, "rawset returns table identity");
    requireInteger(tables->values[1], 42, "rawget sees rawset value");
    requireBoolean(tables->values[2], true, "setmetatable returns table identity");
    requireString(tables->values[3], "sealed", "getmetatable honors protection field");
    requireInteger(tables->values[4], 4, "next key");
    requireInteger(tables->values[5], 8, "next value");
    requireInteger(tables->values[6], 5, "pairs typed iterator");
    requireInteger(tables->values[7], 3, "ipairs exact index sum");
    requireInteger(tables->values[8], 9, "ipairs stops at first nil");

    auto ranges = isolate->call(find(*isolate, *module, "range_ops"));
    require(ranges && ranges->values.size() == 5, "range core result count");
    requireInteger(ranges->values[0], 11, "unpack first");
    require(ranges->values[1].kind() == luax::ValueKind::nil, "unpack preserves nil");
    requireInteger(ranges->values[2], 33, "unpack last");
    requireInteger(ranges->values[3], 8, "negative select first");
    requireInteger(ranges->values[4], 9, "negative select second");

    auto globals = isolate->call(find(*isolate, *module, "globals"));
    require(globals && globals->values.size() == 2, "base globals result count");
    requireBoolean(globals->values[0], true, "module-local _G");
    requireString(globals->values[1], "Luax 0.1 (YanGameStrictV1)", "strict version marker");

    auto strings = isolate->call(find(*isolate, *module, "tostring_ops"));
    require(strings && strings->values.size() == 8, "tostring result count");
    constexpr std::string_view expectedStrings[]{
        "nil", "true", "-9223372036854775808", "1.25", "identity", "custom-value", "table", "function"};
    for (std::size_t index = 0; index < std::size(expectedStrings); ++index) {
        requireString(strings->values[index], expectedStrings[index],
                      "deterministic tostring " + std::to_string(index));
    }

    auto protectedValues = isolate->call(find(*isolate, *module, "protected_ops"));
    require(protectedValues && protectedValues->values.size() == 13, "protected result count");
    requireBoolean(protectedValues->values[0], true, "pcall success");
    requireInteger(protectedValues->values[1], 7, "pcall first result");
    require(protectedValues->values[2].kind() == luax::ValueKind::nil, "pcall preserves nil result");
    requireInteger(protectedValues->values[3], 3, "pcall last result");
    requireBoolean(protectedValues->values[4], false, "pcall failure status");
    requireString(protectedValues->values[5], "raw failure", "pcall preserves level-zero message");
    requireBoolean(protectedValues->values[6], false, "xpcall reports original failure after handling");
    requireString(protectedValues->values[7], "handled:source failure", "xpcall transforms error");
    requireBoolean(protectedValues->values[8], true, "pcall accepts callable table");
    requireInteger(protectedValues->values[9], 10, "callable table result");
    requireBoolean(protectedValues->values[10], true, "nested pcall outer status");
    requireBoolean(protectedValues->values[11], true, "nested pcall inner status");
    requireInteger(protectedValues->values[12], 11, "nested pcall value");

    auto errors = isolate->call(find(*isolate, *module, "error_ops"));
    require(errors && errors->values.size() == 14, "error result count");
    requireBoolean(errors->values[0], false, "object error status");
    requireBoolean(errors->values[1], true, "object error identity");
    requireBoolean(errors->values[2], false, "raw error status");
    requireString(errors->values[3], "unlocated marker", "level zero has no location");
    requireBoolean(errors->values[4], false, "located error status");
    const std::string* locatedMessage = errors->values[5].stringIf();
    require(locatedMessage != nullptr && locatedMessage->find("(typed-base-core):") != std::string::npos &&
                locatedMessage->find("located marker") != std::string::npos,
            "level one source location: " + (locatedMessage != nullptr ? *locatedMessage : "<non-string>"));
    requireBoolean(errors->values[6], false, "level two error status");
    const std::string* levelTwoMessage = errors->values[7].stringIf();
    require(levelTwoMessage != nullptr && levelTwoMessage->find("(typed-base-core):") != std::string::npos &&
                levelTwoMessage->find("level two marker") != std::string::npos,
            "level two source location: " + (levelTwoMessage != nullptr ? *levelTwoMessage : "<non-string>"));
    requireBoolean(errors->values[8], false, "handler failure status");
    requireString(errors->values[9], "error in error handling", "handler failure marker");
    requireBoolean(errors->values[10], true, "xpcall ignores Lua 5.1 extra arguments");
    requireBoolean(errors->values[11], true, "xpcall function observes no extra arguments");
    requireBoolean(errors->values[12], false, "side-effect failure status");
    requireInteger(errors->values[13], 17, "protected failure preserves side effects");

    auto tostringFailures = isolate->call(find(*isolate, *module, "tostring_failure_ops"));
    require(tostringFailures && tostringFailures->values.size() == 4, "tostring failure result count");
    requireBoolean(tostringFailures->values[0], false, "tostring metamethod object failure status");
    requireBoolean(tostringFailures->values[1], true, "tostring metamethod preserves error identity");
    requireBoolean(tostringFailures->values[2], false, "tostring result type failure status");
    require(tostringFailures->values[3].stringIf() != nullptr &&
                tostringFailures->values[3].stringIf()->find("__tostring must return a string") != std::string::npos,
            "tostring result type diagnostic");

    auto stress = isolate->call(find(*isolate, *module, "rollback_stress"));
    require(stress && stress->values.size() == 2, "rollback stress result count");
    requireBoolean(stress->values[0], true, "post-failure protected call succeeds");
    requireInteger(stress->values[1], 23, "post-failure protected call value");

    auto failedAssert = isolate->call(find(*isolate, *module, "bad_assert"));
    requireRuntimeError(failedAssert, "assert rejection");
    require(failedAssert.error().message().find("base assertion marker") != std::string::npos,
            "assert preserves explicit string error object");
    for (std::string_view name : {"missing_type", "bad_base", "bad_rawget", "bad_rawset_key", "bad_next", "bad_select",
                                  "protected_metatable"}) {
        requireRuntimeError(isolate->call(find(*isolate, *module, name)), std::string(name) + " rejection");
    }

    auto second = isolate->compile("function classify() local ok, value = pcall(function() return tostring(42) end) "
                                   "return type(42), ok, value end return true",
                                   "=(base-isolation)");
    require(second.has_value() && isolate->call(*second).has_value(), "second strict module initialization");
    auto removed = isolate->call(find(*isolate, *module, "remove_services"));
    require(removed && removed->values.size() == 4, "first module mutates its base globals");
    for (const luax::OwnedValue& value : removed->values) {
        require(value.kind() == luax::ValueKind::nil, "mutated service is module-local");
    }
    auto isolated = isolate->call(find(*isolate, *second, "classify"));
    require(isolated && isolated->values.size() == 3, "second module base remains callable");
    requireString(isolated->values[0], "integer", "per-module base function identity");
    requireBoolean(isolated->values[1], true, "per-module pcall identity");
    requireString(isolated->values[2], "42", "per-module tostring identity");

    require(isolate->close().has_value(), "strict isolate close");
    require((*runtime)->shutdown().has_value(), "strict runtime shutdown");
}

void verifyCompatibilityOmission() {
    luax::RuntimeConfig config;
    config.languageProfile = luax::LanguageProfile::lua51_compat_v1;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "compatibility runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "compatibility isolate creation");
    auto module =
        isolate->compile("function exposed() return type, tostring, error, pcall, xpcall, _G, _VERSION end return type",
                         "=(compat-base-core)");
    require(module.has_value(), "compatibility module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].kind() == luax::ValueKind::nil,
            "compatibility initializer omits product base core");
    auto exposed = isolate->call(find(*isolate, *module, "exposed"));
    require(exposed && exposed->values.size() == 7, "compatibility omission result count");
    for (const luax::OwnedValue& value : exposed->values) {
        require(value.kind() == luax::ValueKind::nil, "compatibility module omits base globals");
    }
    require(isolate->close().has_value(), "compatibility isolate close");
    require((*runtime)->shutdown().has_value(), "compatibility runtime shutdown");
}

} // namespace

int main() {
    verifyStrictCore();
    verifyCompatibilityOmission();
    return 0;
}
