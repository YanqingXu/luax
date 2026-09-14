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
        std::cerr << "Luax codec contract failed: " << label << '\n';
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
        local vectors = {
            {"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"},
            {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="}, {"foobar", "Zm9vYmFy"}
        }
        for _, item in ipairs(vectors) do
            local raw, expected = item[1], item[2]
            assert(codec.base64encode(raw) == expected, "known Base64 encoding")
            assert(codec.base64encode(buffer.fromstring(raw)) == expected, "buffer encoding")
            assert(buffer.tostring(codec.base64decode(expected)) == raw, "known Base64 decoding")
            local unpadded = string.gsub(expected, "=", "")
            assert(codec.base64urlencode(raw) == unpadded, "known URL encoding")
            assert(buffer.tostring(codec.base64urldecode(unpadded)) == raw, "known URL decoding")
        end
        local binary = string.char(251, 255, 0, 254)
        assert(codec.hexencode(binary) == "fbff00fe", "hex binary encoding")
        assert(codec.hexencode(buffer.fromstring(binary)) == "fbff00fe", "hex buffer encoding")
        assert(buffer.tostring(codec.hexdecode("FbFf00FE")) == binary, "mixed-case hex decoding")
        assert(codec.base64encode(binary) == "+/8A/g==", "standard alphabet and NUL")
        assert(codec.base64urlencode(binary) == "-_8A_g", "URL alphabet and NUL")
        assert(buffer.tostring(codec.base64decode("+/8A/g==")) == binary, "standard binary decoding")
        assert(buffer.tostring(codec.base64urldecode("-_8A_g")) == binary, "URL binary decoding")
        assert(codec.hexencode("") == "" and buffer.len(codec.hexdecode("")) == 0, "empty hex")
        local all_bytes = ""
        for byte = 0, 255 do all_bytes = all_bytes .. string.char(byte) end
        for length = 0, 256 do
            local raw = string.sub(all_bytes, 1, length)
            assert(buffer.tostring(codec.hexdecode(codec.hexencode(raw))) == raw, "all-byte hex roundtrip")
            assert(buffer.tostring(codec.base64decode(codec.base64encode(raw))) == raw, "all-byte Base64 roundtrip")
            assert(buffer.tostring(codec.base64urldecode(codec.base64urlencode(raw))) == raw, "all-byte URL roundtrip")
        end
        for _, invalid in ipairs({"0", "000", "gg", "0 00", "\0000"}) do
            assert(not pcall(codec.hexdecode, invalid), "invalid hex rejected")
        end
        for _, invalid in ipairs({"A", "Zg", "Zg=", "Zg===", "Zh==", "Zm9=", "Zg==\n", "-w==", "_w==",
                                   "=AAA", "AA=A", "AAAA====", "A===", "AA==AAAA", "AA\000A"}) do
            assert(not pcall(codec.base64decode, invalid), "invalid or noncanonical Base64 rejected")
        end
        for _, invalid in ipairs({"A", "AQ==", "+w", "/w", "AR", "AAB", "AAA\n", "AA=A", "AA\000A"}) do
            assert(not pcall(codec.base64urldecode, invalid), "invalid or noncanonical URL rejected")
        end
        assert(not pcall(codec.hexencode, 5) and not pcall(codec.base64encode, {}), "encode type rejection")
        assert(not pcall(codec.base64decode, buffer.fromstring("Zg==")), "decode requires string")
        assert(not pcall(function() codec.hexencode = nil end), "readonly library")
        function henc(source) return codec.hexencode(source) end
        function hdec(source) return codec.hexdecode(source) end
        function benc(source) return codec.base64encode(source) end
        function bdec(source) return codec.base64decode(source) end
        function uenc(source) return codec.base64urlencode(source) end
        function udec(source) return codec.base64urldecode(source) end
        return true
    )lua",
                                   "=(codec-contract)");
    require(module.has_value(), "module compilation");
    auto result = isolate->call(*module);
    require(result.has_value(), result ? "initialization" : result.error().message());
    require(result->values.size() == 1 && result->values[0].booleanIf() && *result->values[0].booleanIf(),
            "Lua assertions");
    for (const char* name : {"henc", "hdec", "benc", "bdec", "uenc", "udec"}) {
        auto function = isolate->findFunction(*module, name);
        require(function.has_value(), std::string(name) + " lookup");
        const luax::OwnedValue source = luax::OwnedValue::string(std::string(16384, 'a'));
        const std::array arguments{source.view()};
        luax::ExecutionOptions options;
        options.limits.nativeWorkBudget = 32;
        auto stopped = isolate->call(*function, arguments, std::move(options));
        require(!stopped && stopped.error().code() == luax::ErrorCode::resource_limit &&
                    stopped.error().stopReason() == luax::StopReason::native_work_limit,
                std::string(name) + " native budget stops transformation");
    }
    auto encode = isolate->findFunction(*module, "henc");
    require(encode.has_value(), "hex encoder lookup");
    const luax::OwnedValue source = luax::OwnedValue::string(std::string(16384, 'a'));
    const std::array arguments{source.view()};
    unsigned events = 0;
    luax::ExecutionOptions cancellation;
    cancellation.observerInterval = std::numeric_limits<std::uint64_t>::max();
    cancellation.observer =
        luax::ExecutionObserver([&](const luax::Safepoint& point) -> luax::Result<luax::SafepointAction> {
            if (point.kind == luax::SafepointKind::native_work && ++events == 17)
                return luax::SafepointAction::cancel_execution;
            return luax::SafepointAction::continue_execution;
        });
    auto cancelled = isolate->call(*encode, arguments, std::move(cancellation));
    require(!cancelled && cancelled.error().stopReason() == luax::StopReason::cancelled && events == 17,
            "cancellation reaches codec loop");
    auto recovered = isolate->call(*encode, arguments);
    require(recovered && recovered->values.size() == 1 && recovered->values[0].stringIf() &&
                recovered->values[0].stringIf()->size() == 32768,
            "codec recovers after cancelled and budgeted calls");
    auto decode = isolate->findFunction(*module, "hdec");
    require(decode.has_value(), "hex decoder lookup");
    const luax::OwnedValue text = luax::OwnedValue::string("00ff41");
    const std::array decodeArguments{text.view()};
    auto bytes = isolate->call(*decode, decodeArguments);
    require(bytes && bytes->values.size() == 1 && bytes->values[0].bufferIf() &&
                bytes->values[0].bufferIf()->size() == 3 && (*bytes->values[0].bufferIf())[0] == std::byte{0} &&
                (*bytes->values[0].bufferIf())[1] == std::byte{255} &&
                (*bytes->values[0].bufferIf())[2] == std::byte{65},
            "decoder publishes owned binary buffer through public facade");
    require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), "shutdown");
    std::cout << "Luax typed codec stdlib contract passed\n";
}
