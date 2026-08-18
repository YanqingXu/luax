#include <luax/Runtime.hpp>

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax typed string stdlib contract failed: " << message << '\n';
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

void requireCode(const luax::Result<luax::CallResult>& result, luax::ErrorCode code, const std::string& context) {
    require(!result && result.error().code() == code, context);
}

void verifyStrictLibrary() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "strict runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "strict isolate creation");
    auto module = isolate->compile(R"lua(
        function surface()
            return string.len and string.sub and string.upper and string.lower and string.reverse and string.rep and
                string.byte and string.char and string.find and string.gsub and string.match and string.gmatch and
                string.format and string.gfind == string.gmatch and string.dump == nil
        end
        function basics()
            local first, zero, last = string.byte("A\000z", 1, 3)
            return string.len("a\000b"), string.sub("abcdef", 2, 4), string.sub("abcdef", -3, -1),
                string.upper("Az-9"), string.lower("aZ-9"), string.reverse("a\000b"), string.rep("xy", 3),
                first, zero, last, string.char(65, 0, 122)
        end
        function methods()
            return ("abc"):upper(), ("abcdef"):sub(2, 4), getmetatable("")
        end
        function patterns()
            local first, last, key, value = string.find("xx key=42 yy", "(%a+)=(%d+)")
            local word, number = string.match("id=77", "(%a+)=(%d+)")
            local balanced = string.match("x(a(b)c)y", "%b()")
            local frontier = string.gsub("one two", "%f[%a]%a+", "X")
            return first, last, key, value, word, number, balanced, frontier
        end
        function pattern_edges()
            local anchored_start, anchored_end = string.find("abc", "^a")
            local backref = string.match("abab", "(%a%a)%1")
            local position = string.match("ab", "()a")
            local with_nul = string.match("a\000b", "%z")
            local replaced, count = string.gsub("ab", "", "@")
            local empty_count = 0
            for _ in string.gmatch("ab", "") do empty_count = empty_count + 1 end
            return anchored_start, anchored_end, backref, position, string.byte(with_nul), replaced, count, empty_count
        end
        function replacements()
            local from_table, table_count = string.gsub("a b c", "(%a)", {a="A", b=false, c=3})
            local meta = setmetatable({}, {__index=function(_, value) return string.upper(value) end})
            local from_meta = string.gsub("aa bb", "%a+", meta)
            local from_function, function_count = string.gsub("x=1 y=2", "(%a)=(%d)",
                function(key, value) return key .. ":" .. value end)
            return from_table, table_count, from_meta, from_function, function_count
        end
        function iterator()
            local iterator = string.gmatch("a1 b22", "(%a)(%d+)")
            local a, one = iterator()
            local b, two = iterator()
            local exhausted = iterator()
            local alias = ""
            for digit in string.gfind("1 2", "%d") do alias = alias .. digit end
            return a, one, b, two, exhausted, alias
        end
        function formats()
            return string.format("%s:%04d:%#x:%.2f:%q", "v", 7, 255, 1.25, "a\000\""),
                string.format("%u", -1), string.format("%08.3d", 7), string.format("%-5.2s", "abcdef")
        end
        function bad_len() return string.len(12) end
        function bad_sub() return string.sub("a", 1.5) end
        function bad_char() return string.char(256) end
        function bad_pattern() return string.match("a", "[") end
        function bad_replacement() return string.gsub("a", ".", true) end
        function bad_precision() return string.format("%f", 9007199254740993) end
        function bad_dump() return string.dump(function() return true end) end
        function huge_rep() return string.rep("x", 70000000) end
        function huge_width() return string.format("%70000000s", "x") end
        function remove_upper() string.upper = nil return string.upper, ("abc"):upper() end
        return true
    )lua",
                                   "=(typed-string-stdlib)");
    require(module.has_value(), "strict module compilation");
    require(isolate->call(*module).has_value(), "strict module initialization");

    auto surface = isolate->call(find(*isolate, *module, "surface"));
    require(surface && surface->values.size() == 1, "surface result count");
    requireBoolean(surface->values[0], true, "13 functions, gfind alias, and dump omission");

    auto basics = isolate->call(find(*isolate, *module, "basics"));
    require(basics && basics->values.size() == 11, "basic result count");
    requireInteger(basics->values[0], 3, "embedded-NUL length");
    requireString(basics->values[1], "bcd", "positive substring");
    requireString(basics->values[2], "def", "negative substring");
    requireString(basics->values[3], "AZ-9", "ASCII upper");
    requireString(basics->values[4], "az-9", "ASCII lower");
    requireString(basics->values[5], std::string("b\0a", 3), "embedded-NUL reverse");
    requireString(basics->values[6], "xyxyxy", "repeat");
    requireInteger(basics->values[7], 65, "first byte");
    requireInteger(basics->values[8], 0, "NUL byte");
    requireInteger(basics->values[9], 122, "last byte");
    requireString(basics->values[10], std::string("A\0z", 3), "byte construction");

    auto methods = isolate->call(find(*isolate, *module, "methods"));
    require(methods && methods->values.size() == 3, "method result count");
    requireString(methods->values[0], "ABC", "protected string upper method");
    requireString(methods->values[1], "bcd", "protected string sub method");
    requireString(methods->values[2], "Luax protected string methods", "string metatable protection");

    auto patterns = isolate->call(find(*isolate, *module, "patterns"));
    require(patterns && patterns->values.size() == 8, "pattern result count");
    requireInteger(patterns->values[0], 4, "pattern find start");
    requireInteger(patterns->values[1], 9, "pattern find end");
    requireString(patterns->values[2], "key", "find capture one");
    requireString(patterns->values[3], "42", "find capture two");
    requireString(patterns->values[4], "id", "match capture one");
    requireString(patterns->values[5], "77", "match capture two");
    requireString(patterns->values[6], "(a(b)c)", "balanced pattern");
    requireString(patterns->values[7], "X X", "frontier pattern");

    auto patternEdges = isolate->call(find(*isolate, *module, "pattern_edges"));
    require(patternEdges && patternEdges->values.size() == 8, "pattern edge result count");
    requireInteger(patternEdges->values[0], 1, "anchored find start");
    requireInteger(patternEdges->values[1], 1, "anchored find end");
    requireString(patternEdges->values[2], "ab", "capture backreference");
    requireInteger(patternEdges->values[3], 1, "position capture");
    requireInteger(patternEdges->values[4], 0, "NUL pattern class");
    requireString(patternEdges->values[5], "@a@b@", "empty-pattern replacement progression");
    requireInteger(patternEdges->values[6], 3, "empty-pattern replacement count");
    requireInteger(patternEdges->values[7], 3, "empty gmatch progression");

    auto replacements = isolate->call(find(*isolate, *module, "replacements"));
    require(replacements && replacements->values.size() == 5, "replacement result count");
    requireString(replacements->values[0], "A b 3", "table replacement and false fallback");
    requireInteger(replacements->values[1], 3, "table replacement count");
    requireString(replacements->values[2], "AA BB", "table metamethod replacement");
    requireString(replacements->values[3], "x:1 y:2", "function replacement");
    requireInteger(replacements->values[4], 2, "function replacement count");

    auto iterator = isolate->call(find(*isolate, *module, "iterator"));
    require(iterator && iterator->values.size() == 6, "iterator result count");
    requireString(iterator->values[0], "a", "iterator capture one");
    requireString(iterator->values[1], "1", "iterator capture two");
    requireString(iterator->values[2], "b", "iterator second match");
    requireString(iterator->values[3], "22", "iterator second capture");
    requireNil(iterator->values[4], "iterator exhaustion");
    requireString(iterator->values[5], "12", "gfind aliases gmatch");

    auto formats = isolate->call(find(*isolate, *module, "formats"));
    require(formats && formats->values.size() == 4, "format result count");
    requireString(formats->values[0], std::string("v:0007:0xff:1.25:\"a\\000\\\"\""), "deterministic format");
    requireString(formats->values[1], "18446744073709551615", "unsigned integer bit pattern");
    requireString(formats->values[2], "     007", "integer precision disables zero padding");
    requireString(formats->values[3], "ab   ", "string width and precision");

    for (std::string_view name :
         {"bad_len", "bad_sub", "bad_char", "bad_pattern", "bad_replacement", "bad_dump", "huge_rep", "huge_width"}) {
        requireCode(isolate->call(find(*isolate, *module, name)), luax::ErrorCode::runtime_error,
                    std::string(name) + " rejection");
    }
    requireCode(isolate->call(find(*isolate, *module, "bad_precision")), luax::ErrorCode::precision_loss,
                "lossy integer format rejection");

    auto second = isolate->compile(
        "function probe() return string.upper('second'), ('method'):upper(), string.dump end return true",
        "=(string-isolation)");
    require(second.has_value() && isolate->call(*second).has_value(), "second module initialization");
    auto removed = isolate->call(find(*isolate, *module, "remove_upper"));
    require(removed && removed->values.size() == 2, "first module mutation result count");
    requireNil(removed->values[0], "first module mutates its explicit string table");
    requireString(removed->values[1], "ABC", "protected canonical method table remains available");
    auto isolated = isolate->call(find(*isolate, *second, "probe"));
    require(isolated && isolated->values.size() == 3, "second module isolation result count");
    requireString(isolated->values[0], "SECOND", "second module explicit table isolation");
    requireString(isolated->values[1], "METHOD", "second module method surface");
    requireNil(isolated->values[2], "dump omitted in every strict module");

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
    auto module = isolate->compile("function exposed() return string end return string", "=(compat-string)");
    require(module.has_value(), "compatibility module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1, "compatibility initializer result");
    requireNil(initialized->values[0], "compatibility initializer omits product string");
    auto exposed = isolate->call(find(*isolate, *module, "exposed"));
    require(exposed && exposed->values.size() == 1, "compatibility function result");
    requireNil(exposed->values[0], "compatibility module omits string table");
    require(isolate->close().has_value(), "compatibility isolate close");
    require((*runtime)->shutdown().has_value(), "compatibility runtime shutdown");
}

} // namespace

int main() {
    verifyStrictLibrary();
    verifyCompatibilityOmission();
    return 0;
}
