#include <luax/Runtime.hpp>

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax typed table stdlib contract failed: " << message << '\n';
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

void requireNil(const luax::OwnedValue& value, const std::string& context) {
    require(value.kind() == luax::ValueKind::nil, context);
}

void requireRuntimeError(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    const auto result = isolate.call(find(isolate, module, name));
    require(!result && result.error().code() == luax::ErrorCode::runtime_error,
            std::string(name) + " runtime rejection");
}

void verifyStrictLibrary() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "strict runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "strict isolate creation");
    auto module = isolate->compile(R"lua(
        function surface()
            return table.insert and table.remove and table.concat and table.sort and table.foreach and
                table.foreachi and table.maxn and table.getn and table.pack and table.unpack and table.move ~= nil
        end
        function basics()
            local values = {1, 3}
            table.insert(values, 2, 2)
            table.insert(values, 4)
            local removed = table.remove(values, 2)
            local missing = table.remove(values, 99)
            return table.concat(values, ":"), removed, missing, table.getn(values),
                table.maxn({[1]=true, [9007199254740993]=true, [2.5]=true}),
                table.concat({9223372036854775807, "x"}, ":")
        end
        function sorting()
            local ascending = {4, 1, 3, 2}
            table.sort(ascending)
            local descending = {1, 4, 2, 3}
            table.sort(descending, function(a, b) return a > b end)
            local mt = {__lt=function(a, b) return a.key < b.key end}
            local objects = {setmetatable({key=3}, mt), setmetatable({key=1}, mt), setmetatable({key=2}, mt)}
            table.sort(objects)
            return table.concat(ascending, ""), table.concat(descending, ""),
                objects[1].key, objects[2].key, objects[3].key
        end
        function rooted_sort_snapshot()
            local values = {{key=3}, {key=1}, {key=2}}
            table.sort(values, function(a, b)
                values[1], values[2], values[3] = nil, nil, nil
                local garbage = {}
                for i = 1, 2000 do garbage[i] = {string.rep("x", 32), i} end
                return a.key < b.key
            end)
            return values[1].key, values[2].key, values[3].key
        end
        function packing_and_move()
            local packed = table.pack("a", nil, "c")
            local a, b, c = table.unpack(packed, 1, packed.n)
            local same = {10, 20, 30, 40}
            table.move(same, 1, 3, 2)
            local destination = {}
            local returned = table.move(same, 2, 4, 9007199254740993, destination)
            return packed.n, a, b, c, same[1], same[2], same[3], same[4],
                returned == destination, destination[9007199254740993], destination[9007199254740994],
                destination[9007199254740995]
        end
        function iteration()
            local total = table.foreach({a=10, b=20, c=30}, function(_, value)
                if value == 20 then return value end
            end)
            local indexed = table.foreachi({"a", "b", "c"}, function(index, value)
                if index == 2 then return value end
            end)
            local snapshot = {a={value=1}, b={value=2}, c={value=3}}
            local sum = 0
            table.foreach(snapshot, function(key, value)
                snapshot[key] = nil
                local garbage = {}
                for i = 1, 500 do garbage[i] = {i} end
                sum = sum + value.value
            end)
            return total, indexed, sum
        end
        function bad_table() return table.insert(true, 1) end
        function bad_position() return table.insert({}, 1.5, 1) end
        function bad_comparator() return table.sort({}, true) end
        function hostile_comparator() return table.sort({2, 1}, function() return true end) end
        function bad_concat() return table.concat({"a", true}) end
        function bad_move_target() return table.move({}, 1, 1, 1, true) end
        function move_overflow() return table.move({[1]=1}, 1, 2, 9223372036854775807) end
        function huge_unpack() return table.unpack({1}, 1, 70000000) end
        function remove_sort() table.sort = nil return table.sort end
        return true
    )lua",
                                   "=(typed-table-stdlib)");
    require(module.has_value(), "strict module compilation");
    require(isolate->call(*module).has_value(), "strict module initialization");

    auto surface = isolate->call(find(*isolate, *module, "surface"));
    require(surface && surface->values.size() == 1, "surface result count");
    requireBoolean(surface->values[0], true, "all 11 table functions exist");

    auto basics = isolate->call(find(*isolate, *module, "basics"));
    require(basics && basics->values.size() == 6, "basic result count");
    requireString(basics->values[0], "1:3:4", "insert/remove/concat result");
    requireInteger(basics->values[1], 2, "removed value");
    requireNil(basics->values[2], "out-of-range remove");
    requireInteger(basics->values[3], 3, "exact getn result");
    requireInteger(basics->values[4], 9007199254740993LL, "exact maxn result");
    requireString(basics->values[5], "9223372036854775807:x", "exact integer concat");

    auto sorting = isolate->call(find(*isolate, *module, "sorting"));
    require(sorting && sorting->values.size() == 5, "sorting result count");
    requireString(sorting->values[0], "1234", "default ascending sort");
    requireString(sorting->values[1], "4321", "custom descending sort");
    requireInteger(sorting->values[2], 1, "metamethod sort first");
    requireInteger(sorting->values[3], 2, "metamethod sort second");
    requireInteger(sorting->values[4], 3, "metamethod sort third");

    auto rooted = isolate->call(find(*isolate, *module, "rooted_sort_snapshot"));
    require(rooted && rooted->values.size() == 3, "rooted sort result count");
    requireInteger(rooted->values[0], 1, "rooted sort first");
    requireInteger(rooted->values[1], 2, "rooted sort second");
    requireInteger(rooted->values[2], 3, "rooted sort third");

    auto packed = isolate->call(find(*isolate, *module, "packing_and_move"));
    require(packed && packed->values.size() == 12, "pack/move result count");
    requireInteger(packed->values[0], 3, "pack.n exact integer");
    requireString(packed->values[1], "a", "unpack first");
    requireNil(packed->values[2], "unpack preserves nil");
    requireString(packed->values[3], "c", "unpack third");
    requireInteger(packed->values[4], 10, "overlap move source first");
    requireInteger(packed->values[5], 10, "overlap move target first");
    requireInteger(packed->values[6], 20, "overlap move target second");
    requireInteger(packed->values[7], 30, "overlap move target third");
    requireBoolean(packed->values[8], true, "move returns destination");
    requireInteger(packed->values[9], 10, "exact destination key one");
    requireInteger(packed->values[10], 20, "exact destination key two");
    requireInteger(packed->values[11], 30, "exact destination key three");

    auto iteration = isolate->call(find(*isolate, *module, "iteration"));
    require(iteration && iteration->values.size() == 3, "iteration result count");
    requireInteger(iteration->values[0], 20, "foreach early result");
    requireString(iteration->values[1], "b", "foreachi early result");
    requireInteger(iteration->values[2], 6, "foreach rooted mutation snapshot");

    for (std::string_view name : {"bad_table", "bad_position", "bad_comparator", "hostile_comparator", "bad_concat",
                                  "bad_move_target", "move_overflow", "huge_unpack"}) {
        requireRuntimeError(*isolate, *module, name);
    }

    auto second = isolate->compile("function probe() return table.sort ~= nil, table.getn({1,2}) end return true",
                                   "=(table-isolation)");
    require(second.has_value() && isolate->call(*second).has_value(), "second module initialization");
    auto removed = isolate->call(find(*isolate, *module, "remove_sort"));
    require(removed && removed->values.size() == 1, "first module mutation result count");
    requireNil(removed->values[0], "first module mutates its table library");
    auto isolated = isolate->call(find(*isolate, *second, "probe"));
    require(isolated && isolated->values.size() == 2, "second module isolation result count");
    requireBoolean(isolated->values[0], true, "second module retains table.sort");
    requireInteger(isolated->values[1], 2, "second module table behavior");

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
    auto module = isolate->compile("function exposed() return table end return table", "=(compat-table)");
    require(module.has_value(), "compatibility module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1, "compatibility initializer result");
    requireNil(initialized->values[0], "compatibility initializer omits product table");
    auto exposed = isolate->call(find(*isolate, *module, "exposed"));
    require(exposed && exposed->values.size() == 1, "compatibility function result");
    requireNil(exposed->values[0], "compatibility module omits table library");
    require(isolate->close().has_value(), "compatibility isolate close");
    require((*runtime)->shutdown().has_value(), "compatibility runtime shutdown");
}

} // namespace

int main() {
    verifyStrictLibrary();
    verifyCompatibilityOmission();
    return 0;
}
