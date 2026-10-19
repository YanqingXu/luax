#include <luax/Runtime.hpp>

#include "bytecode/opcode.hpp"
#include "core/buffer.hpp"
#include "core/function.hpp"
#include "core/userdata.hpp"
#include "runtime/binary_chunk.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <memory_resource>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax LUX-500 bytecode-format contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

std::uint32_t readU32(std::span<const std::byte> bytes, std::size_t offset) {
    require(offset <= bytes.size() && bytes.size() - offset >= 4, "u32 fixture offset is in range");
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index) {
        value |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[offset + index])) << (index * 8U);
    }
    return value;
}

std::uint64_t readU64(std::span<const std::byte> bytes, std::size_t offset) {
    require(offset <= bytes.size() && bytes.size() - offset >= 8, "u64 fixture offset is in range");
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < 8; ++index) {
        value |= static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(bytes[offset + index])) << (index * 8U);
    }
    return value;
}

void writeU32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value) {
    require(offset <= bytes.size() && bytes.size() - offset >= 4, "u32 mutation offset is in range");
    for (std::size_t index = 0; index < 4; ++index) {
        bytes[offset + index] = std::byte((value >> (index * 8U)) & 0xffU);
    }
}

luax::BinarySink appendTo(std::vector<std::byte>& output) {
    return luax::BinarySink([&output](std::span<const std::byte> bytes) -> luax::Status {
        output.insert(output.end(), bytes.begin(), bytes.end());
        return {};
    });
}

template <typename Function> void requireBinaryError(Function&& function, const std::string& message) {
    try {
        function();
    } catch (const luax::core::BinaryChunkError&) {
        return;
    }
    fail(message);
}

} // 命名空间

int main() {
    static_assert(luax::currentBytecodeFormat == luax::BytecodeFormatVersion::lux3);
    static_assert(luax::bytecodeEndianness == luax::BytecodeEndianness::little);
    static_assert(luax::bytecodeIntegerBytes == 8);
    static_assert(luax::bytecodeWordBytes == 4);
    static_assert(luax::bytecodeInstructionBytes == 4);
    static_assert(luax::bytecodeNumberBytes == 8);
    static_assert(luax::bytecodeRequiredFeatures == 0x03);
    static_assert(luax::bytecodeIntegerConstantTag == 9);
    static_assert(luax::bytecodeBufferConstantTag == 11);

    constexpr std::string_view sourceName = "=(lux500)";
    constexpr luax::core::LuaInteger exactInteger = 9007199254740993LL;
    constexpr std::array<std::byte, 5> payload{
        std::byte{0x00}, std::byte{0x7f}, std::byte{0x80}, std::byte{0xfe}, std::byte{0xff}};

    luax::core::EngineContext producer(std::make_shared<std::pmr::unsynchronized_pool_resource>());
    luax::core::GarbageCollector& producerGc = producer.gc();
    luax::core::Proto* proto = producerGc.createRoot<luax::core::Proto>();
    proto->setLanguageVersion(luax::core::currentLanguageVersion);
    proto->setSource(producer.strings().intern(sourceName));
    proto->setMaxStackSize(2);
    proto->addInstruction(luax::core::CREATE_ABx(luax::core::OpCode::LOADK, 0, 0));
    proto->addInstruction(luax::core::CREATE_ABx(luax::core::OpCode::LOADK, 1, 1));
    proto->addInstruction(luax::core::CREATE_ABC(luax::core::OpCode::RETURN, 0, 3, 0));
    (void)proto->appendConstantSlot(luax::core::Value(exactInteger));

    luax::core::Userdata* buffer = producerGc.createRoot<luax::core::Userdata>(payload.size());
    luax::core::initializeBuffer(*buffer);
    std::copy(payload.begin(), payload.end(), luax::core::mutableBufferBytes(*buffer).begin());
    (void)proto->appendConstantSlot(luax::core::Value(buffer));
    producerGc.removeRoot(buffer);
    (void)proto->appendConstantSlot(luax::core::Value(std::numeric_limits<luax::core::LuaInteger>::min()));
    (void)proto->appendConstantSlot(luax::core::Value(std::numeric_limits<luax::core::LuaInteger>::max()));

    require(luax::core::BytecodeVerifier::verify(*proto).has_value(),
            "verifier accepts only the built-in tagged buffer constant alongside exact integers");

    luax::core::BinaryChunkWriteLimits writeLimits;
    writeLimits.maxOutputBytes = 4096;
    writeLimits.maxBufferBytes = payload.size();
    const luax::core::LuaVector<std::byte> encoded = luax::core::writeBinaryChunk(*proto, producer.globalState(), writeLimits);
    const std::span<const std::byte> bytes(encoded.data(), encoded.size());
    require(bytes.size() > 64, "frozen bytecode fixture has a complete payload");
    constexpr std::array<std::byte, 20> expectedHeader{
        std::byte{0x1b}, std::byte{'L'},  std::byte{'u'},  std::byte{'a'},  std::byte{0x51},
        std::byte{0x03}, std::byte{0x01}, std::byte{0x08}, std::byte{0x04}, std::byte{0x04},
        std::byte{0x08}, std::byte{0x03}, std::byte{'L'},  std::byte{'U'},  std::byte{'X'},
        std::byte{'3'},  std::byte{0x01}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00},
    };
    require(std::equal(expectedHeader.begin(), expectedHeader.end(), bytes.begin()),
            "LUX3 header freezes signature/version/little-endian/wire widths/features/language");

    proto->setLanguageVersion(luax::core::currentLanguageVersion + 1);
    require(!luax::core::BytecodeVerifier::verify(*proto), "verifier rejects an unsupported root language version");
    requireBinaryError([&] { (void)luax::core::writeBinaryChunk(*proto, producer.globalState(), writeLimits); },
                       "writer rejects an unsupported root language version");
    proto->setLanguageVersion(luax::core::currentLanguageVersion);

    luax::core::Proto* child = producerGc.createRoot<luax::core::Proto>();
    child->setMaxStackSize(1);
    child->addInstruction(luax::core::CREATE_ABC(luax::core::OpCode::RETURN, 0, 1, 0));
    child->setLanguageVersion(luax::core::currentLanguageVersion + 1);
    proto->addProto(child);
    producerGc.removeRoot(child);
    require(!luax::core::BytecodeVerifier::verify(*proto), "verifier rejects an unsupported nested language version");
    requireBinaryError([&] { (void)luax::core::writeBinaryChunk(*proto, producer.globalState(), writeLimits); },
                       "writer rejects an unsupported nested language version");
    child->setLanguageVersion(luax::core::currentLanguageVersion);
    require(luax::core::BytecodeVerifier::verify(*proto).has_value(), "supported nested language versions are accepted");

    std::size_t position = expectedHeader.size();
    require(readU32(bytes, position) == sourceName.size(), "root source length uses a little-endian u32 word");
    position += 4 + sourceName.size();
    position += 8 + 4; // 行号范围加上四个单字节函数元数据字段
    require(readU32(bytes, position) == 3, "instruction count uses a little-endian u32 word");
    position += 4 + 3 * 4;
    require(readU32(bytes, position) == 4, "constant count uses a little-endian u32 word");
    position += 4;
    require(bytes[position] == std::byte{luax::bytecodeIntegerConstantTag} &&
                readU64(bytes, position + 1) == std::bit_cast<std::uint64_t>(exactInteger),
            "integer constant tag preserves its exact two's-complement 64-bit payload");
    position += 1 + 8;
    const std::size_t bufferTagOffset = position;
    require(bytes[position] == std::byte{luax::bytecodeBufferConstantTag} &&
                readU32(bytes, position + 1) == payload.size() &&
                std::equal(payload.begin(), payload.end(), bytes.begin() + static_cast<std::ptrdiff_t>(position + 5)),
            "buffer constant tag preserves a bounded length-prefixed byte payload");
    position += 1 + 4 + payload.size();
    require(bytes[position] == std::byte{luax::bytecodeIntegerConstantTag} &&
                readU64(bytes, position + 1) == std::bit_cast<std::uint64_t>(std::numeric_limits<luax::core::LuaInteger>::min()),
            "INT64_MIN has a stable little-endian wire payload");
    position += 1 + 8;
    require(bytes[position] == std::byte{luax::bytecodeIntegerConstantTag} &&
                readU64(bytes, position + 1) == std::bit_cast<std::uint64_t>(std::numeric_limits<luax::core::LuaInteger>::max()),
            "INT64_MAX has a stable little-endian wire payload");

    luax::core::BinaryChunkWriteLimits tooSmallWrite = writeLimits;
    tooSmallWrite.maxBufferBytes = payload.size() - 1;
    requireBinaryError([&] { (void)luax::core::writeBinaryChunk(*proto, producer.globalState(), tooSmallWrite); },
                       "writer rejects aggregate buffer constants beyond the configured byte limit");

    luax::core::EngineContext reader(std::make_shared<std::pmr::unsynchronized_pool_resource>());
    luax::core::ChunkReaderLimits readerLimits;
    readerLimits.maxInputBytes = 4096;
    readerLimits.maxBufferBytes = payload.size();
    luax::core::Proto* decoded = luax::core::readBinaryChunk(bytes, reader.globalState(), readerLimits);
    require(decoded->getConstantCount() == 4 && decoded->getConstant(0).isInteger() &&
                decoded->getConstant(0).asInteger() == exactInteger && decoded->getConstant(1).isUserdata() &&
                luax::core::isBuffer(decoded->getConstant(1).asUserdata()) &&
                std::equal(payload.begin(), payload.end(), luax::core::bufferBytes(*decoded->getConstant(1).asUserdata()).begin()),
            "reader reconstructs exact integer and built-in buffer constants without a generic userdata path");
    reader.gc().removeRoot(decoded);

    luax::core::ChunkReaderLimits tooSmallRead = readerLimits;
    tooSmallRead.maxBufferBytes = payload.size() - 1;
    requireBinaryError([&] { (void)luax::core::readBinaryChunk(bytes, reader.globalState(), tooSmallRead); },
                       "reader rejects aggregate buffer constants beyond the configured byte limit");

    luax::core::Proto* unsupported = producerGc.createRoot<luax::core::Proto>();
    unsupported->setLanguageVersion(luax::core::currentLanguageVersion);
    unsupported->setMaxStackSize(1);
    unsupported->addInstruction(luax::core::CREATE_ABC(luax::core::OpCode::RETURN, 0, 1, 0));
    luax::core::Userdata* generic = producerGc.createRoot<luax::core::Userdata>(1);
    (void)unsupported->appendConstantSlot(luax::core::Value(generic));
    producerGc.removeRoot(generic);
    require(!luax::core::BytecodeVerifier::verify(*unsupported), "verifier rejects generic userdata constants");
    requireBinaryError([&] { (void)luax::core::writeBinaryChunk(*unsupported, producer.globalState(), writeLimits); },
                       "writer rejects generic userdata constants");
    producerGc.removeRoot(unsupported);

    std::vector<std::byte> portableBytes(bytes.begin(), bytes.end());
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "public Runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "public Isolate creation");
    auto module = isolate->loadBytecode(portableBytes, "=(lux500-public)");
    require(module.has_value(), "public loader accepts frozen LUX3 bytecode");
    auto result = isolate->call(*module);
    require(result && result->values.size() == 2 && result->values[0].integerIf() != nullptr &&
                *result->values[0].integerIf() == exactInteger && result->values[1].bufferIf() != nullptr &&
                std::equal(payload.begin(), payload.end(), result->values[1].bufferIf()->begin()),
            "public Runtime executes exact integer and buffer constants from LUX3");

    std::vector<std::byte> rewritten;
    require(isolate->writeBytecode(*module, appendTo(rewritten)).has_value() && rewritten == portableBytes,
            "load/write is byte-for-byte deterministic for frozen LUX3");

    for (const std::size_t offset : {std::size_t{4}, std::size_t{5}, std::size_t{6}, std::size_t{7},
                                     std::size_t{8}, std::size_t{9}, std::size_t{10}, std::size_t{11},
                                     std::size_t{12}, std::size_t{15}}) {
        std::vector<std::byte> tampered = portableBytes;
        tampered[offset] ^= std::byte{0x01};
        auto rejected = isolate->loadBytecode(tampered, "=(lux500-header-tamper)");
        require(!rejected && rejected.error().code() == luax::ErrorCode::bytecode_rejected,
                "every frozen header identity field fails closed when changed");
    }

    std::vector<std::byte> legacyV2 = portableBytes;
    legacyV2[5] = std::byte{0x02};
    legacyV2[15] = std::byte{'2'};
    legacyV2[11] = std::byte{0x00};
    auto rejectedV2 = isolate->loadBytecode(legacyV2, "=(legacy-lux2)");
    require(!rejectedV2 && rejectedV2.error().code() == luax::ErrorCode::bytecode_rejected,
            "unfrozen LUX2 bytecode is never silently migrated");

    std::vector<std::byte> oversizedBuffer = portableBytes;
    writeU32(oversizedBuffer, bufferTagOffset + 1, std::numeric_limits<std::uint32_t>::max());
    auto rejectedBuffer = isolate->loadBytecode(oversizedBuffer, "=(oversized-buffer-constant)");
    require(!rejectedBuffer && rejectedBuffer.error().code() == luax::ErrorCode::bytecode_rejected,
            "public loader rejects an oversized buffer constant before allocation/publication");

    require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), "public Runtime shutdown");
    producerGc.removeRoot(proto);

    std::cout << "Luax LUX-500 bytecode-format contract passed\n";
    return 0;
}
