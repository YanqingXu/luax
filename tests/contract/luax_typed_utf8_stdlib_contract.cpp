#include <luax/Runtime.hpp>

#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <utility>

namespace {
void require(bool condition, const std::string& label) {
    if (!condition) {
        std::cerr << "Luax UTF-8 contract failed: " << label << '\n';
        std::exit(1);
    }
}
} // namespace

int main() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile(R"lua(
        local scalar_values = {65, 0, 2047, 2048, 55295, 57344, 65536, 1114111}
        local byte_positions = {1, 2, 3, 5, 8, 11, 14, 18}
        local text = utf8.char(unpack(scalar_values))
        assert(#text == 21 and utf8.validate(text) and utf8.len(text) == 8, "strict scalar widths")
        assert(utf8.char() == "" and utf8.len("") == 0 and utf8.validate(""), "empty strings")
        local actual = {utf8.codepoint(text, 1, -1)}
        for index = 1, #actual do assert(actual[index] == scalar_values[index], "scalar roundtrip") end
        assert(#actual == 8 and utf8.codepoint(text, -4) == 1114111, "negative byte position")
        assert(utf8.len(text, 3, 5) == 2 and utf8.len(text, 3, 3) == 1, "inclusive scalar-start range")
        assert(utf8.len(text, 22, 21) == 0, "empty final range")
        local count, position_sum, scalar_sum = 0, 0, 0
        for position, scalar in utf8.codes(text) do
            count = count + 1
            assert(position == byte_positions[count] and scalar == scalar_values[count], "iterator values")
            position_sum, scalar_sum = position_sum + position, scalar_sum + scalar
        end
        assert(count == 8 and position_sum == 62 and scalar_sum == 1296446, "iterator totals")
        assert(utf8.offset(text, 3) == 3 and utf8.offset(text, -1) == 18, "forward/backward offsets")
        assert(utf8.offset(text, -2) == 14 and utf8.offset(text, 0, 20) == 18, "containing scalar")
        assert(utf8.offset(text, 0, -2) == 18 and utf8.offset(text, 9) == 22, "negative index and end sentinel")
        assert(utf8.offset(text, 10) == nil and utf8.offset(text, -9) == nil, "offset outside text")
        assert(utf8.offset("", 0) == 1 and utf8.offset("", 1) == 1 and utf8.offset("", -1) == nil, "empty offsets")
        local bad_count, bad_position = utf8.len(text, 4, 4)
        assert(bad_count == nil and bad_position == 4, "continuation range rejected")
        assert(not pcall(utf8.offset, text, 1, 4), "nonzero offset starts on boundary")
        assert(not pcall(utf8.len, text, 0), "zero byte index rejected")
        assert(not pcall(utf8.len, text, 1, 22), "last byte beyond text rejected")
        assert(not pcall(utf8.char, 55296) and not pcall(utf8.char, 57343), "surrogates rejected")
        assert(not pcall(utf8.char, -1) and not pcall(utf8.char, 1114112), "scalar range rejected")
        assert(not pcall(utf8.char, "65") and not pcall(utf8.char, 65.0), "no scalar coercion")
        assert(not pcall(utf8.validate, 7) and not pcall(utf8.len, text, 1.5), "argument types")
        local malformed = {
            string.char(128), string.char(192,128), string.char(193,191), string.char(224,128,128),
            string.char(237,160,128), string.char(244,144,128,128), string.char(245,128,128,128),
            string.char(255), string.char(226,130), string.char(226,65,128), string.char(240,128,128,128)
        }
        for _, invalid in ipairs(malformed) do
            local valid, bad = utf8.validate("A" .. invalid)
            local length, length_bad = utf8.len("A" .. invalid)
            assert(valid == false and bad == 2 and length == nil and length_bad == 2, "invalid start location")
            assert(not pcall(utf8.codepoint, invalid), "codepoint rejects malformed bytes")
            assert(not pcall(function() for _ in utf8.codes(invalid) do end end), "iterator rejects malformed bytes")
            assert(not pcall(utf8.offset, invalid, 0), "offset validates entire input")
        end
        for index = 0, 1023 do
            local scalar = index * 997 % 55296
            local encoded = utf8.char(scalar)
            assert(utf8.validate(encoded) and utf8.len(encoded) == 1 and utf8.codepoint(encoded) == scalar, "sampled scalar roundtrip")
        end
        assert(not pcall(function() utf8.char = nil end), "readonly library")
        function scan(source) return utf8.validate(source) end
        function size(source) return utf8.len(source) end
        function locate(source) return utf8.offset(source, -1) end
        function collect(source) return select('#', utf8.codepoint(source, 1, -1)) end
        return true
    )lua",
                                   "=(utf8-contract)");
    require(module.has_value(), "module compilation");
    auto result = isolate->call(*module);
    require(result.has_value(), result ? "initialization" : result.error().message());
    require(result->values.size() == 1 && result->values[0].booleanIf() && *result->values[0].booleanIf(),
            "Lua assertions");

    const luax::OwnedValue source = luax::OwnedValue::string(std::string(16384, 'a'));
    const std::array arguments{source.view()};
    for (const char* name : {"scan", "size", "locate", "collect"}) {
        auto function = isolate->findFunction(*module, name);
        require(function.has_value(), std::string(name) + " lookup");
        luax::ExecutionOptions options;
        options.limits.nativeWorkBudget = 32;
        auto stopped = isolate->call(*function, arguments, std::move(options));
        require(!stopped && stopped.error().code() == luax::ErrorCode::resource_limit &&
                    stopped.error().stopReason() == luax::StopReason::native_work_limit,
                std::string(name) + " native budget stops long scan");
    }
    auto scan = isolate->findFunction(*module, "scan");
    require(scan.has_value(), "scan lookup");
    unsigned events = 0;
    luax::ExecutionOptions cancellation;
    cancellation.observerInterval = std::numeric_limits<std::uint64_t>::max();
    cancellation.observer =
        luax::ExecutionObserver([&](const luax::Safepoint& point) -> luax::Result<luax::SafepointAction> {
            if (point.kind == luax::SafepointKind::native_work && ++events == 17)
                return luax::SafepointAction::cancel_execution;
            return luax::SafepointAction::continue_execution;
        });
    auto cancelled = isolate->call(*scan, arguments, std::move(cancellation));
    require(!cancelled && cancelled.error().stopReason() == luax::StopReason::cancelled && events == 17,
            "cancellation reaches UTF-8 loop");
    auto recovered = isolate->call(*scan, arguments);
    require(recovered && recovered->values.size() == 1 && recovered->values[0].booleanIf() &&
                *recovered->values[0].booleanIf(),
            "scan recovers after cancelled and budgeted calls");
    require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), "shutdown");
    std::cout << "Luax typed UTF-8 stdlib contract passed\n";
}
