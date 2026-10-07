#include <luax/Runtime.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax typed byte-I/O contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

luax::SourceProvider fragmentedText(std::string_view text, std::size_t pieceSize) {
    return luax::SourceProvider([source = std::string(text), position = std::size_t{0}, pieceSize,
                                 scratch = std::array<std::byte, 17>{},
                                 emptyPiece = true]() mutable -> luax::Result<luax::SourceChunk> {
        // The previous span may expire as soon as this callback starts, including the EOF callback.
        scratch.fill(std::byte{0xff});
        if (emptyPiece) {
            emptyPiece = false;
            return luax::SourceChunk::data({});
        }
        if (position == source.size()) {
            return luax::SourceChunk::end();
        }
        const std::size_t count = std::min({pieceSize, scratch.size(), source.size() - position});
        for (std::size_t index = 0; index < count; ++index) {
            scratch[index] = std::byte(static_cast<unsigned char>(source[position + index]));
        }
        position += count;
        emptyPiece = true;
        return luax::SourceChunk::data(std::span<const std::byte>(scratch.data(), count));
    });
}

luax::SourceProvider fragmentedBytes(std::vector<std::byte> bytes, std::size_t pieceSize) {
    return luax::SourceProvider([source = std::move(bytes), position = std::size_t{0}, pieceSize,
                                 scratch = std::array<std::byte, 19>{},
                                 emptyPiece = true]() mutable -> luax::Result<luax::SourceChunk> {
        scratch.fill(std::byte{0xff});
        if (emptyPiece) {
            emptyPiece = false;
            return luax::SourceChunk::data({});
        }
        if (position == source.size()) {
            return luax::SourceChunk::end();
        }
        const std::size_t count = std::min({pieceSize, scratch.size(), source.size() - position});
        std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(position), count, scratch.begin());
        position += count;
        emptyPiece = true;
        return luax::SourceChunk::data(std::span<const std::byte>(scratch.data(), count));
    });
}

luax::BinarySink appendTo(std::vector<std::byte>& output) {
    return luax::BinarySink([&output](std::span<const std::byte> bytes) -> luax::Status {
        output.insert(output.end(), bytes.begin(), bytes.end());
        return {};
    });
}

void requireInitializerResult(luax::Isolate isolate, luax::ModuleHandle module, const std::string& context) {
    auto result = isolate.call(module);
    require(result && result->values.size() == 2, context + " result count");
    require(result->values[0].integerIf() != nullptr && *result->values[0].integerIf() == 42,
            context + " integer result");
    require(result->values[1].stringIf() != nullptr && *result->values[1].stringIf() == "typed-io",
            context + " string result");
}

} // namespace

int main() {
    static_assert(luax::currentBytecodeFormat == luax::BytecodeFormatVersion::lux3);
    static_assert(luax::bytecodeEndianness == luax::BytecodeEndianness::little);
    static_assert(luax::bytecodeIntegerBytes == 8 && luax::bytecodeWordBytes == 4 &&
                  luax::bytecodeInstructionBytes == 4 && luax::bytecodeNumberBytes == 8);
    static_assert(luax::bytecodeRequiredFeatures == 0x03 && luax::bytecodeIntegerConstantTag == 9 &&
                  luax::bytecodeBufferConstantTag == 11);
    static_assert(!std::is_copy_constructible_v<luax::SourceProvider>);
    static_assert(std::is_nothrow_move_constructible_v<luax::SourceProvider>);
    static_assert(!std::is_copy_constructible_v<luax::BinarySink>);
    static_assert(std::is_nothrow_move_constructible_v<luax::BinarySink>);
    static_assert(
        std::is_same_v<luax::SourceProvider::Callback, luax::MoveOnlyFunction<luax::Result<luax::SourceChunk>()>>);
    static_assert(
        std::is_same_v<luax::BinarySink::Callback, luax::MoveOnlyFunction<luax::Status(std::span<const std::byte>)>>);

    constexpr std::string_view source = R"lua(
        function exact_answer() return 9007199254740993 end
        return 42, "typed-io"
    )lua";

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");

    std::optional<luax::Error> sourceReentry;
    bool sourcePublished = false;
    auto sourceWithReentry = luax::SourceProvider([&]() -> luax::Result<luax::SourceChunk> {
        if (sourcePublished) {
            return luax::SourceChunk::end();
        }
        sourcePublished = true;
        auto nested = isolate->close();
        require(!nested, "source callback reentry is rejected");
        sourceReentry = nested.error();
        return luax::SourceChunk::data(std::as_bytes(std::span<const char>(source.data(), source.size())));
    });
    auto reentryModule = isolate->compile(std::move(sourceWithReentry), "=(typed-source-reentry)");
    require(reentryModule.has_value(), "compile continues after rejected source reentry");
    require(sourceReentry && sourceReentry->code() == luax::ErrorCode::invalid_state,
            "source callback reentry error code");

    auto module = isolate->compile(fragmentedText(source, 3), "=(typed-byte-io)");
    require(module.has_value(), "fragmented source compilation");

    std::vector<std::byte> bytecode;
    std::optional<luax::Error> sinkReentry;
    auto reentrantSink = luax::BinarySink([&](std::span<const std::byte> bytes) -> luax::Status {
        auto nested = isolate->close();
        require(!nested, "binary sink reentry is rejected");
        sinkReentry = nested.error();
        bytecode.insert(bytecode.end(), bytes.begin(), bytes.end());
        return {};
    });
    auto written = isolate->writeBytecode(*module, std::move(reentrantSink));
    require(written.has_value(), "typed binary sink output");
    require(sinkReentry && sinkReentry->code() == luax::ErrorCode::invalid_state, "binary sink reentry error code");
    require(bytecode.size() > 20, "profiled bytecode has a payload");
    require(bytecode[0] == std::byte{0x1b} && bytecode[1] == std::byte{'L'} && bytecode[2] == std::byte{'u'} &&
                bytecode[3] == std::byte{'a'},
            "private bytecode magic");
    require(bytecode[4] == std::byte{0x51} && bytecode[5] == std::byte{0x03} &&
                bytecode[6] == std::byte{0x01} && bytecode[7] == std::byte{0x08} &&
                bytecode[8] == std::byte{0x04} && bytecode[9] == std::byte{0x04} &&
                bytecode[10] == std::byte{0x08} && bytecode[11] == std::byte{0x03},
            "portable bytecode version, endian, word widths, and feature bits");
    require(bytecode[12] == std::byte{'L'} && bytecode[13] == std::byte{'U'} && bytecode[14] == std::byte{'X'} &&
                bytecode[15] == std::byte{'3'},
            "private bytecode marker");
    require(bytecode[16] == std::byte{0x01} && bytecode[17] == std::byte{0x00} && bytecode[18] == std::byte{0x02} &&
                bytecode[19] == std::byte{0x00},
            "strict language profile wire identity");

    requireInitializerResult(*isolate, *module, "source module");
    auto exact = isolate->findFunction(*module, "exact_answer");
    require(exact.has_value(), "source module exact function lookup");
    auto exactResult = isolate->call(*exact);
    require(exactResult && exactResult->values.size() == 1 && exactResult->values[0].integerIf() != nullptr &&
                *exactResult->values[0].integerIf() == 9007199254740993LL,
            "source module exact integer");

    auto loaded = isolate->loadBytecode(fragmentedBytes(bytecode, 5), "=(typed-bytecode-load)");
    require(loaded.has_value(), "fragmented bytecode loading");
    requireInitializerResult(*isolate, *loaded, "bytecode module");
    auto loadedExact = isolate->findFunction(*loaded, "exact_answer");
    require(loadedExact.has_value(), "bytecode module exact function lookup");
    auto loadedExactResult = isolate->call(*loadedExact);
    require(loadedExactResult && loadedExactResult->values[0].integerIf() != nullptr &&
                *loadedExactResult->values[0].integerIf() == 9007199254740993LL,
            "bytecode module exact integer");

    auto providerFailure = isolate->compile(luax::SourceProvider([]() -> luax::Result<luax::SourceChunk> {
                                                return std::unexpected(luax::Error(luax::ErrorCode::runtime_error,
                                                                                   luax::ErrorPhase::configuration,
                                                                                   "injected provider failure"));
                                            }),
                                            "=(provider-failure)");
    require(!providerFailure && providerFailure.error().code() == luax::ErrorCode::runtime_error &&
                providerFailure.error().phase() == luax::ErrorPhase::compilation,
            "source provider structured failure mapping");
    auto throwingProvider = isolate->compile(luax::SourceProvider([]() -> luax::Result<luax::SourceChunk> {
                                                 throw std::runtime_error("injected provider exception");
                                             }),
                                             "=(provider-throw)");
    require(!throwingProvider && throwingProvider.error().code() == luax::ErrorCode::internal_error,
            "source provider exception mapping");
    auto emptyProvider = isolate->compile(luax::SourceProvider{}, "=(empty-provider)");
    require(!emptyProvider && emptyProvider.error().code() == luax::ErrorCode::invalid_argument,
            "empty source provider rejection");

    auto rejectedSink =
        isolate->writeBytecode(*module, luax::BinarySink([](std::span<const std::byte>) -> luax::Status {
            return std::unexpected(
                luax::Error(luax::ErrorCode::runtime_error, luax::ErrorPhase::configuration, "injected sink failure"));
        }));
    require(!rejectedSink && rejectedSink.error().code() == luax::ErrorCode::runtime_error &&
                rejectedSink.error().phase() == luax::ErrorPhase::loading,
            "binary sink structured failure mapping");
    auto throwingSink =
        isolate->writeBytecode(*module, luax::BinarySink([](std::span<const std::byte>) -> luax::Status {
            throw std::runtime_error("injected sink exception");
        }));
    require(!throwingSink && throwingSink.error().code() == luax::ErrorCode::internal_error,
            "binary sink exception mapping");
    auto emptySink = isolate->writeBytecode(*module, luax::BinarySink{});
    require(!emptySink && emptySink.error().code() == luax::ErrorCode::invalid_argument, "empty binary sink rejection");

    for (const auto& invalidConfig : {[] {
                                          luax::RuntimeConfig value;
                                          value.maxSourcePieces = 0;
                                          return value;
                                      }(),
                                      [] {
                                          luax::RuntimeConfig value;
                                          value.maxBytecodeBytes = 0;
                                          return value;
                                      }(),
                                      [] {
                                          luax::RuntimeConfig value;
                                          value.maxBytecodePieces = 0;
                                          return value;
                                      }()}) {
        auto invalidRuntime = luax::Runtime::create(invalidConfig);
        require(!invalidRuntime && invalidRuntime.error().code() == luax::ErrorCode::invalid_argument &&
                    invalidRuntime.error().phase() == luax::ErrorPhase::configuration,
                "zero byte-I/O bound rejection");
    }

    std::vector<std::byte> trailing = bytecode;
    trailing.push_back(std::byte{0});
    auto trailingLoad = isolate->loadBytecode(trailing, "=(trailing-bytecode)");
    require(!trailingLoad && trailingLoad.error().code() == luax::ErrorCode::bytecode_rejected &&
                trailingLoad.error().stopReason() == luax::StopReason::verifier_rejection,
            "trailing bytecode rejection");
    auto truncatedLoad = isolate->loadBytecode(std::span<const std::byte>(bytecode.data(), bytecode.size() / 2),
                                               "=(truncated-bytecode)");
    require(!truncatedLoad && truncatedLoad.error().code() == luax::ErrorCode::bytecode_rejected,
            "truncated bytecode rejection");

    luax::RuntimeConfig compatibilityConfig;
    compatibilityConfig.languageProfile = luax::LanguageProfile::lua51_compat_v1;
    auto compatibilityRuntime = luax::Runtime::create(compatibilityConfig);
    require(compatibilityRuntime.has_value(), "compatibility runtime creation");
    auto compatibilityIsolate = (*compatibilityRuntime)->createIsolate();
    require(compatibilityIsolate.has_value(), "compatibility isolate creation");
    auto profileMismatch = compatibilityIsolate->loadBytecode(bytecode, "=(profile-mismatch)");
    require(!profileMismatch && profileMismatch.error().code() == luax::ErrorCode::bytecode_rejected,
            "cross-profile bytecode rejection");
    require(compatibilityIsolate->close().has_value() && (*compatibilityRuntime)->shutdown().has_value(),
            "compatibility runtime shutdown");

    luax::RuntimeConfig boundedConfig;
    boundedConfig.maxModulesPerIsolate = 1;
    boundedConfig.maxSourcePieces = 2;
    boundedConfig.maxBytecodePieces = 2;
    auto boundedRuntime = luax::Runtime::create(boundedConfig);
    require(boundedRuntime.has_value(), "bounded runtime creation");
    auto boundedIsolate = (*boundedRuntime)->createIsolate();
    require(boundedIsolate.has_value(), "bounded isolate creation");
    auto tooManySourcePieces = boundedIsolate->compile(fragmentedText("return 1", 1), "=(source-pieces)");
    require(!tooManySourcePieces && tooManySourcePieces.error().code() == luax::ErrorCode::resource_limit,
            "source piece limit");
    auto validAfterFailure = boundedIsolate->compile("return 1", "=(source-retry)");
    require(validAfterFailure.has_value(), "failed provider does not consume module capacity");
    require(boundedIsolate->unload(*validAfterFailure).has_value(), "bounded source module unload");
    auto tooManyBytecodePieces = boundedIsolate->loadBytecode(fragmentedBytes(bytecode, 1), "=(bytecode-pieces)");
    require(!tooManyBytecodePieces && tooManyBytecodePieces.error().code() == luax::ErrorCode::resource_limit,
            "bytecode piece limit");
    auto validLoadAfterFailure = boundedIsolate->loadBytecode(bytecode, "=(bytecode-retry)");
    require(validLoadAfterFailure.has_value(), "failed bytecode provider does not consume module capacity");
    require(boundedIsolate->close().has_value() && (*boundedRuntime)->shutdown().has_value(),
            "bounded runtime shutdown");

    luax::RuntimeConfig outputConfig;
    outputConfig.maxBytecodeBytes = 32;
    auto outputRuntime = luax::Runtime::create(outputConfig);
    require(outputRuntime.has_value(), "output-bounded runtime creation");
    auto outputIsolate = (*outputRuntime)->createIsolate();
    auto outputModule = outputIsolate->compile("return 1", "=(output-limit)");
    require(outputModule.has_value(), "output-bounded source compilation");
    std::vector<std::byte> rejectedOutput;
    auto outputLimit = outputIsolate->writeBytecode(*outputModule, appendTo(rejectedOutput));
    require(!outputLimit && outputLimit.error().code() == luax::ErrorCode::code_generation_error &&
                rejectedOutput.empty(),
            "bytecode output limit fails before sink publication");
    require(outputIsolate->close().has_value() && (*outputRuntime)->shutdown().has_value(),
            "output-bounded runtime shutdown");

    std::atomic<bool> wrongThreadProviderInvoked = false;
    std::optional<luax::ErrorCode> wrongThreadCode;
    std::thread wrongThread([isolate = *isolate, &wrongThreadProviderInvoked, &wrongThreadCode]() mutable {
        auto result =
            isolate.compile(luax::SourceProvider([&wrongThreadProviderInvoked]() -> luax::Result<luax::SourceChunk> {
                                wrongThreadProviderInvoked = true;
                                return luax::SourceChunk::end();
                            }),
                            "=(wrong-thread-provider)");
        if (!result) {
            wrongThreadCode = result.error().code();
        }
    });
    wrongThread.join();
    require(wrongThreadCode == luax::ErrorCode::wrong_thread && !wrongThreadProviderInvoked,
            "wrong-thread rejection occurs before provider invocation");

    require(isolate->unload(*module).has_value(), "source module unload");
    auto staleWrite = isolate->writeBytecode(*module, appendTo(bytecode));
    require(!staleWrite && staleWrite.error().code() == luax::ErrorCode::stale_handle,
            "stale module bytecode output rejection");
    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");

    std::cout << "Luax typed byte-I/O contract passed\n";
    return 0;
}
