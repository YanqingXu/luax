#include <luax/Runtime.hpp>

#include <array>
#include <bit>
#include <cfenv>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <memory_resource>
#include <optional>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax json/random stdlib contract failed: " << message << '\n';
    std::exit(1);
}
void require(bool condition, const std::string& message) {
    if (!condition)
        fail(message);
}

struct Fixture {
    std::unique_ptr<luax::Runtime> runtime;
    luax::Isolate isolate;
    luax::ModuleHandle module;

    Fixture(std::string_view source, luax::RuntimeConfig config = {}) {
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "runtime create");
        runtime = std::move(*created);
        auto isolated = runtime->createIsolate();
        require(isolated.has_value(), "isolate create");
        isolate = *isolated;
        auto compiled = isolate.compile(source, "=(json-random-contract)");
        require(compiled.has_value(), compiled ? "" : "compile: " + compiled.error().message());
        module = *compiled;
        auto initialized = isolate.call(module);
        require(initialized.has_value(), initialized ? "" : "initialize: " + initialized.error().message());
    }
    luax::FunctionHandle find(std::string_view name) const {
        auto result = isolate.findFunction(module, name);
        require(result.has_value(), "function lookup: " + std::string(name));
        return *result;
    }
    luax::Result<luax::CallResult> call(std::string_view name) const {
        return isolate.call(find(name));
    }
    luax::Result<luax::CallResult> call(std::string_view name, const luax::OwnedValue& value) const {
        const std::array arguments{value.view()};
        return isolate.call(find(name), arguments);
    }
    void truth(std::string_view name) const {
        auto result = call(name);
        require(result.has_value(), result ? "" : std::string(name) + ": " + result.error().message());
        require(result->values.size() == 1 && result->values[0].booleanIf() && *result->values[0].booleanIf(),
                std::string(name) + " returns true");
    }
};

constexpr std::string_view Program = R"lua(
    local rejectionStream = random.new(3)
    function roundtrip()
        local doc = json.decode('{"z":null,"a":[1,1.0,-0.0,9007199254740993],"empty":[],"object":{}}')
        assert(doc.z == json.null)
        assert(type(doc.a[1]) == 'integer' and type(doc.a[2]) == 'number')
        assert(type(doc.a[3]) == 'number' and 1 / doc.a[3] == -math.huge)
        assert(doc.a[4] == 9007199254740993)
        assert(json.encode(doc) == '{"a":[1,1.0,-0.0,9007199254740993],"empty":[],"object":{},"z":null}')
        assert(json.encode(json.array()) == '[]' and json.encode(json.object()) == '{}')
        assert(json.encode({}) == '{}' and json.encode({1,2}) == '[1,2]')
        assert(json.encode(json.null) == 'null' and json.decode('null') == json.null)
        assert(json.decode('-9223372036854775808') == integer.minsigned)
        assert(json.decode('9223372036854775807') == integer.maxsigned)
        assert(json.encode(integer.minsigned) == '-9223372036854775808')
        assert(json.encode(integer.maxsigned) == '9223372036854775807')
        return true
    end
    function constructors()
        local source = {}
        local a = json.array(source)
        local o = json.object(source)
        a[1] = 7
        o.value = 9
        assert(source[1] == nil and source.value == nil)
        assert(json.encode(source) == '{}')
        a[1] = nil
        assert(json.encode(a) == '[]')
        local shared = {nested = {value = 3}}
        local copy = json.object(shared)
        assert(copy ~= shared and copy.nested == shared.nested)
        local raw = setmetatable({a=1}, {__index=function() error('index called') end,
            __pairs=function() error('pairs called') end, __tostring=function() error('tostring called') end})
        assert(json.encode(raw) == '{"a":1}')
        assert(json.encode({left=shared,right=shared}) == '{"left":{"nested":{"value":3}},"right":{"nested":{"value":3}}}')
        return true
    end
    function escapes()
        local text = json.decode('"\\u4e2d\\ud83d\\ude00\\u0000\\n\\t\\\"\\\\"')
        assert(string.byte(text, 8) == 0 and string.byte(text, 9) == 10)
        assert(json.decode(json.encode(text)) == text)
        assert(json.encode(string.char(0,1,31)) == '"\\u0000\\u0001\\u001f"')
        assert(json.decode(' "ok" \n\t') == 'ok')
        return true
    end
    function parse(text) local value = json.decode(text) return true end
    function encodearg(value) return json.encode(value) end
    function bad_nil() return json.encode(nil) end
    function bad_buffer() return json.encode(buffer.create(1)) end
    function bad_function() return json.encode(function() end) end
    function bad_nan() return json.encode(0 / 0) end
    function bad_infinity() return json.encode(math.huge) end
    function bad_hole() return json.encode({[1]=1,[3]=3}) end
    function bad_mixed() return json.encode({1,a=2}) end
    function bad_boolean_key() return json.encode({[true]=1}) end
    function bad_cycle() local t = {} t.self = t return json.encode(t) end
    function bad_array() return json.array({[2]=1}) end
    function bad_object() return json.object({1}) end
    function bad_utf8() return json.encode(string.char(192,175)) end
    function bad_json_mutate() json.encode = nil end
    function bad_null_mutate() json.null.value = 1 end
    function stress()
        local kept = json.decode('{"a":[null,{"key":"survivor"}],"e":[]}')
        local stream = random.new(8)
        local snapshot = random.clone(stream)
        for i = 1, 2000 do
            local tree = json.decode('{"a":[null,{"key":"survivor"}],"e":[]}')
            assert(tree.a[1] == json.null and tree.a[2].key == 'survivor')
        end
        assert(json.encode(kept) == '{"a":[null,{"key":"survivor"}],"e":[]}')
        assert(random.number(stream) == random.number(snapshot))
        return true
    end
    function random_vectors()
        return random.number(random.new(0)), random.integer(random.new(0), integer.minsigned, integer.maxsigned)
    end
    function random_contract()
        local first = random.new(123)
        local second = random.new(123)
        assert(random.number(first) == random.number(second))
        local saved = random.clone(first)
        random.number(second)
        for i = 1, 100 do
            assert(random.integer(first,-19,37) == random.integer(saved,-19,37))
            local n = random.number(second)
            assert(n >= 0.0 and n < 1.0)
        end
        assert(random.integer(first,17,17) == 17)
        math.randomseed(99)
        local expected = math.random()
        math.randomseed(99)
        random.number(first)
        assert(math.random() == expected)
        local independent = random.clone(first)
        math.randomseed(123456)
        assert(random.number(first) == random.number(independent))
        return true
    end
    function random_rejections()
        local stream = random.new(3)
        for i = 1, 100 do random.integer(stream, integer.minsigned, 0) end
        return true
    end
    function random_rejection_once()
        return random.integer(rejectionStream, integer.minsigned, 0)
    end
    function bad_seed() return random.new(1.0) end
    function bad_stream() return random.number(buffer.create(8)) end
    function bad_null_stream() return random.clone(json.null) end
    function bad_bounds() return random.integer(random.new(1),2,1) end
    function bad_number_bounds() return random.integer(random.new(1),0.0,1) end
    function bad_random_mutate() random.new = nil end
    function stream_escape() return random.new(1) end
    return true
)lua";

void verifyValues() {
    luax::RuntimeConfig config;
    config.taggedScalarTypes.push_back({{42, 1}, "PlayerId", 64});
    Fixture fixture(Program, std::move(config));
    for (std::string_view name : {"roundtrip", "constructors", "escapes", "random_contract"}) {
        fixture.truth(name);
    }
    const auto beforeGc = fixture.isolate.metricsSnapshot();
    fixture.truth("stress");
    const auto afterGc = fixture.isolate.metricsSnapshot();
    require(beforeGc && afterGc && afterGc->gc.collectedObjects > beforeGc->gc.collectedObjects &&
                afterGc->gc.completedCycles > beforeGc->gc.completedCycles,
            "surviving JSON graph and random stream cross actual completed GC cycles");
    const auto vectors = fixture.call("random_vectors");
    require(vectors && vectors->values.size() == 2, "random vector result count");
    require(vectors->values[0].numberIf() && *vectors->values[0].numberIf() == 0.8833108082136426,
            "SplitMix64 seed-zero binary64 golden vector");
    require(vectors->values[1].integerIf() &&
                *vectors->values[1].integerIf() == std::bit_cast<std::int64_t>(0x6220a8397b1dcdafULL),
            "SplitMix64 seed-zero full signed range golden vector");
    for (std::string_view name :
         {"bad_nil",    "bad_buffer",      "bad_function",    "bad_nan",           "bad_infinity",
          "bad_hole",   "bad_mixed",       "bad_boolean_key", "bad_cycle",         "bad_array",
          "bad_object", "bad_utf8",        "bad_json_mutate", "bad_null_mutate",   "bad_seed",
          "bad_stream", "bad_null_stream", "bad_bounds",      "bad_number_bounds", "bad_random_mutate"}) {
        auto result = fixture.call(name);
        require(!result && result.error().code() == luax::ErrorCode::runtime_error,
                "strict rejection: " + std::string(name));
    }
    const auto tag = luax::OwnedValue::taggedScalar({42, 1}, std::numeric_limits<std::uint64_t>::max());
    require(!fixture.call("encodearg", tag), "TaggedScalar cannot be serialized implicitly");
    const auto escaped = fixture.call("stream_escape");
    require(!escaped && escaped.error().code() == luax::ErrorCode::unsupported_value,
            "random stream does not widen detached OwnedValue");
    auto other = fixture.isolate.compile(
        "function probe() return json.encode(json.array()), random.number(random.new(0)) end return true",
        "=(json-random-other-module)");
    require(other && fixture.isolate.call(*other), "second module install");
    auto probe = fixture.isolate.findFunction(*other, "probe");
    auto isolated = fixture.isolate.call(*probe);
    require(isolated && isolated->values.size() == 2 && isolated->values[0].stringIf() &&
                *isolated->values[0].stringIf() == "[]",
            "second module libraries remain intact");
}

void verifyMalformedAndBudgets() {
    Fixture fixture(Program);
    for (const std::string& text : std::array<std::string, 22>{"",
                                                               " ",
                                                               "nullx",
                                                               "{}{}",
                                                               "[1,]",
                                                               "{\"a\":1,}",
                                                               "{\"a\":1,\"\\u0061\":2}",
                                                               "[",
                                                               "{",
                                                               "01",
                                                               "-01",
                                                               "+1",
                                                               "1.",
                                                               "1e",
                                                               "1e400",
                                                               "NaN",
                                                               "Infinity",
                                                               "\"\\ud800\"",
                                                               "\"\\udc00\"",
                                                               "\"\\ud800\\u0041\"",
                                                               "\"\xc0\xaf\"",
                                                               "\"\n\""}) {
        const auto result = fixture.call("parse", luax::OwnedValue::string(text));
        require(!result, "malformed JSON rejected: " + text);
    }
    for (std::string text : {"9223372036854775808", "-9223372036854775809"}) {
        const auto result = fixture.call("parse", luax::OwnedValue::string(std::move(text)));
        require(!result && result.error().code() == luax::ErrorCode::integer_overflow,
                "out-of-int64 lexeme rejects without floating fallback");
    }
    luax::ExecutionOptions options;
    options.limits.nativeWorkBudget = 40;
    auto work = fixture.isolate.call(fixture.find("random_rejections"), {}, std::move(options));
    require(!work && work.error().stopReason() == luax::StopReason::native_work_limit,
            "independent random retries consume native work");
    luax::ExecutionOptions retryOptions;
    retryOptions.limits.nativeWorkBudget = 1;
    auto retry = fixture.isolate.call(fixture.find("random_rejection_once"), {}, std::move(retryOptions));
    require(!retry && retry.error().stopReason() == luax::StopReason::native_work_limit,
            "seed-three first rejected sample charges the retry before advancing again");
    const auto payload = luax::OwnedValue::string("[1,2,3,4,5,6,7,8,9]");
    const std::array args{payload.view()};
    luax::ExecutionOptions parseOptions;
    parseOptions.limits.nativeWorkBudget = 8;
    auto parse = fixture.isolate.call(fixture.find("parse"), args, std::move(parseOptions));
    require(!parse && parse.error().stopReason() == luax::StopReason::native_work_limit,
            "JSON parser work is interruptible");
    fixture.truth("roundtrip");

    luax::RuntimeConfig config;
    config.standardLibraries.jsonInputBytes = 64;
    config.standardLibraries.jsonOutputBytes = 16;
    config.standardLibraries.jsonDepth = 2;
    config.standardLibraries.jsonNodes = 5;
    Fixture bounded("function parse(s) local v=json.decode(s) return true end "
                    "function output() return json.encode(string.rep('x',20)) end return true",
                    std::move(config));
    require(bounded.call("parse", luax::OwnedValue::string("[[0]]")).has_value(), "depth limit inclusive boundary");
    require(!bounded.call("parse", luax::OwnedValue::string("[[[0]]]")), "depth limit exceeded");
    require(bounded.call("parse", luax::OwnedValue::string("[1,2,3,4]")).has_value(), "node limit inclusive boundary");
    require(!bounded.call("parse", luax::OwnedValue::string("[1,2,3,4,5]")), "node limit exceeded");
    require(!bounded.call("parse", luax::OwnedValue::string(std::string(65, ' '))), "input limit exceeded");
    require(!bounded.call("output"), "encoded byte limit exceeded");
}

void verifyFloatingNumbers() {
    Fixture fixture("function decode(s) return json.decode(s) end return true");
    const auto exact = [&](std::string_view text, std::uint64_t bits) {
        const auto result = fixture.call("decode", luax::OwnedValue::string(std::string(text)));
        require(result.has_value(), result ? "" : "decode " + std::string(text) + ": " + result.error().message());
        require(result->values.size() == 1 && result->values[0].numberIf() &&
                    std::bit_cast<std::uint64_t>(*result->values[0].numberIf()) == bits,
                "correctly rounded binary64 and floating identity: " + std::string(text));
    };
    const auto outOfRange = [&](std::string_view text) {
        const auto result = fixture.call("decode", luax::OwnedValue::string(std::string(text)));
        require(!result && result.error().code() == luax::ErrorCode::runtime_error &&
                    result.error().message().find("number out of range") != std::string::npos,
                "nonrepresentable binary64 rejected: " + std::string(text));
    };
    struct Case {
        std::string_view text;
        std::uint64_t bits;
    };
    constexpr Case cases[] = {
        {"0.0", 0x0000000000000000ULL},
        {"-0.0", 0x8000000000000000ULL},
        {"0e999999999999999999999999", 0x0000000000000000ULL},
        {"-0e-999999999999999999999999", 0x8000000000000000ULL},
        {"1e0", 0x3ff0000000000000ULL},
        {"0.1", 0x3fb999999999999aULL},
        {"-0.1", 0xbfb999999999999aULL},
        {"9007199254740993.0", 0x4340000000000000ULL},
        {"1.00000000000000011102230246251565404236316680908203125", 0x3ff0000000000000ULL},
        {"1.000000000000000111022302462515654042363166809082031251", 0x3ff0000000000001ULL},
        {"1.000000000000000111022302462515654042363166809082031249", 0x3ff0000000000000ULL},
        {"1.00000000000000033306690738754696212708950042724609375", 0x3ff0000000000002ULL},
        {"2.2250738585072014e-308", 0x0010000000000000ULL},
        {"2.225073858507201e-308", 0x000fffffffffffffULL},
        {"4.9406564584124654e-324", 0x0000000000000001ULL},
        {"-5e-324", 0x8000000000000001ULL},
        {"2.4703282292062328e-324", 0x0000000000000001ULL},
        {"7.410984687618698e-324", 0x0000000000000001ULL},
        {"7.410984687618699e-324", 0x0000000000000002ULL},
        {"1.7976931348623157e308", 0x7fefffffffffffffULL},
        {"1.7976931348623158e308", 0x7fefffffffffffffULL},
        {"-1.7976931348623157e308", 0xffefffffffffffffULL},
    };
    for (const auto& test : cases)
        exact(test.text, test.bits);
    for (std::string_view text : {"1.7976931348623159e308", "-1e400", "1e-400", "-1e-400", "2.4703282292062327e-324",
                                  "1e999999999999999999999999", "1e-999999999999999999999999"})
        outOfRange(text);
    exact("1." + std::string(4096, '0') + "1", 0x3ff0000000000000ULL);

    const int originalRounding = std::fegetround();
    require(originalRounding != -1, "read host rounding mode");
    for (const int mode : {FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) {
        require(std::fesetround(mode) == 0, "set host rounding mode");
        for (const auto& test : cases)
            exact(test.text, test.bits);
        outOfRange("1e-400");
        require(std::fegetround() == mode, "JSON conversion restores caller rounding mode on success and failure");
    }
    require(std::fesetround(originalRounding) == 0, "restore host rounding mode");

    // Locale availability varies by runner. When a comma-decimal locale is
    // installed, exercise it without making the contract depend on locale packs.
    const std::string originalLocale = std::setlocale(LC_NUMERIC, nullptr);
    for (const char* name : {"de_DE.UTF-8", "fr_FR.UTF-8", "German_Germany.1252"}) {
        if (std::setlocale(LC_NUMERIC, name) == nullptr)
            continue;
        require(std::localeconv()->decimal_point[0] == ',', "selected comma-decimal locale");
        exact("1.25", 0x3ff4000000000000ULL);
        exact("-5e-324", 0x8000000000000001ULL);
        require(!fixture.call("decode", luax::OwnedValue::string("1,25")), "JSON rejects locale decimal separator");
        break;
    }
    require(std::setlocale(LC_NUMERIC, originalLocale.c_str()) != nullptr, "restore host numeric locale");
}

class FailingResource final : public luax::MemoryResource {
public:
    std::size_t live = 0;
    std::optional<std::size_t> remaining;

private:
    void* do_allocate(std::size_t size, std::size_t alignment) override {
        if (remaining) {
            if (*remaining == 0) {
                remaining.reset();
                throw std::bad_alloc();
            }
            --*remaining;
        }
        void* result = std::pmr::new_delete_resource()->allocate(size, alignment);
        live += size;
        return result;
    }
    void do_deallocate(void* pointer, std::size_t size, std::size_t alignment) override {
        require(size <= live, "allocator accounting");
        live -= size;
        std::pmr::new_delete_resource()->deallocate(pointer, size, alignment);
    }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }
};

void verifyAllocationFailures() {
    auto memory = std::make_shared<FailingResource>();
    {
        luax::RuntimeConfig config;
        config.memoryResource = memory;
        Fixture fixture(
            "function parse() local t=json.decode('{\"a\":[null,{\"k\":\"v\"}],\"b\":{},\"n\":1.25,\"s\":5e-324}') "
            "assert(t.a[1]==json.null and t.a[2].k=='v' and t.n==1.25 and t.s>0.0) return true end return true",
            std::move(config));
        const auto function = fixture.find("parse");
        std::size_t failures = 0;
        for (std::size_t index = 0; index < 96; ++index) {
            memory->remaining = index;
            auto result = fixture.isolate.call(function);
            memory->remaining.reset();
            if (!result)
                ++failures;
            fixture.truth("parse");
        }
        require(failures >= 8, "allocation failures reached nested native JSON building");
        require(fixture.isolate.close().has_value(), "close after native JSON allocation failures");
        require(fixture.runtime->shutdown().has_value(), "shutdown after allocation failures");
    }
    require(memory->live == 0, "temporary roots and trees release all allocator memory");
}

} // 命名空间

int main() {
    verifyValues();
    verifyMalformedAndBudgets();
    verifyFloatingNumbers();
    verifyAllocationFailures();
    std::cout << "Luax json/random stdlib contract passed\n";
}
