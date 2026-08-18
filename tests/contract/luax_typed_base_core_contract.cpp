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
        function remove_type() type = nil return type end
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

    auto failedAssert = isolate->call(find(*isolate, *module, "bad_assert"));
    requireRuntimeError(failedAssert, "assert rejection");
    require(failedAssert.error().message().find("base assertion marker") != std::string::npos,
            "assert preserves explicit string error object");
    for (std::string_view name : {"missing_type", "bad_base", "bad_rawget", "bad_rawset_key", "bad_next", "bad_select",
                                  "protected_metatable"}) {
        requireRuntimeError(isolate->call(find(*isolate, *module, name)), std::string(name) + " rejection");
    }

    auto second = isolate->compile("function classify() return type(42) end return true", "=(base-isolation)");
    require(second.has_value() && isolate->call(*second).has_value(), "second strict module initialization");
    auto removed = isolate->call(find(*isolate, *module, "remove_type"));
    require(removed && removed->values.size() == 1 && removed->values[0].kind() == luax::ValueKind::nil,
            "first module mutates its base global");
    auto isolated = isolate->call(find(*isolate, *second, "classify"));
    require(isolated && isolated->values.size() == 1, "second module base remains callable");
    requireString(isolated->values[0], "integer", "per-module base function identity");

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
        isolate->compile("function exposed() return type, _G, _VERSION end return type", "=(compat-base-core)");
    require(module.has_value(), "compatibility module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].kind() == luax::ValueKind::nil,
            "compatibility initializer omits product base core");
    auto exposed = isolate->call(find(*isolate, *module, "exposed"));
    require(exposed && exposed->values.size() == 3, "compatibility omission result count");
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
