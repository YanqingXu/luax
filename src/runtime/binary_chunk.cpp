/**
 * @file binary_chunk.cpp
 * @brief Bounded typed codec for the portable, profiled LUX3 bytecode format.
 */

#include "runtime/binary_chunk.hpp"

#include "core/buffer.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/userdata.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/binary_chunk_format.hpp"
#include "vm/state/global_state.hpp"

#include <algorithm>
#include <bit>
#include <limits>

namespace Lua {
namespace {

constexpr usize portableHeaderBytes = 20;

[[nodiscard]] LanguageProfile parsePortableHeader(std::span<const std::byte> input) {
    if (input.size() < portableHeaderBytes) {
        throw BinaryChunkError("truncated binary chunk");
    }
    constexpr std::byte magic[]{std::byte{0x1b}, std::byte{'L'}, std::byte{'u'}, std::byte{'a'}};
    if (!std::equal(std::begin(magic), std::end(magic), input.begin())) {
        throw BinaryChunkError("not a Luax binary chunk");
    }
    if (std::to_integer<u8>(input[4]) != BinaryChunkFormat::Lua51Version ||
        std::to_integer<u8>(input[5]) != BinaryChunkFormat::LuaxPortableV3 ||
        std::to_integer<u8>(input[6]) != BinaryChunkFormat::LittleEndian ||
        std::to_integer<u8>(input[7]) != BinaryChunkFormat::IntegerBytes ||
        std::to_integer<u8>(input[8]) != BinaryChunkFormat::WordBytes ||
        std::to_integer<u8>(input[9]) != BinaryChunkFormat::InstructionBytes ||
        std::to_integer<u8>(input[10]) != BinaryChunkFormat::NumberBytes ||
        std::to_integer<u8>(input[11]) != BinaryChunkFormat::RequiredFeatures) {
        throw BinaryChunkError("unsupported Luax binary chunk format");
    }
    const auto marker = std::as_bytes(
        std::span(BinaryChunkFormat::PortableV3Marker.data(), BinaryChunkFormat::PortableV3Marker.size()));
    if (!std::equal(marker.begin(), marker.end(), input.begin() + 12)) {
        throw BinaryChunkError("invalid Luax portable chunk marker");
    }
    u32 wireId = 0;
    for (usize index = 0; index < 4; ++index) {
        wireId |= static_cast<u32>(std::to_integer<u8>(input[16 + index])) << (index * 8);
    }
    const LanguageProfile profile = languageProfileFromWireId(wireId);
    if (!isKnownLanguageProfile(profile)) {
        throw BinaryChunkError("binary chunk has an unsupported language profile identity");
    }
    return profile;
}

class ChunkWriter final {
public:
    ChunkWriter(GlobalState& global, const BinaryChunkWriteLimits& limits, LanguageProfile profile)
        : output_(LuaStdAllocator<std::byte>(global.getAllocator())), limits_(limits), profile_(profile) {}

    [[nodiscard]] LuaVector<std::byte> write(const Proto& root) {
        if (!isKnownLanguageProfile(profile_)) {
            throw BinaryChunkError("binary chunk has no supported language profile");
        }
        bytes(std::as_bytes(std::span("\x1bLua", static_cast<usize>(4))));
        byte(BinaryChunkFormat::Lua51Version);
        byte(BinaryChunkFormat::LuaxPortableV3);
        byte(BinaryChunkFormat::LittleEndian);
        byte(BinaryChunkFormat::IntegerBytes);
        byte(BinaryChunkFormat::WordBytes);
        byte(BinaryChunkFormat::InstructionBytes);
        byte(BinaryChunkFormat::NumberBytes);
        byte(BinaryChunkFormat::RequiredFeatures);
        bytes(std::as_bytes(
            std::span(BinaryChunkFormat::PortableV3Marker.data(), BinaryChunkFormat::PortableV3Marker.size())));
        u32Value(languageProfileWireId(profile_));
        proto(root, 1, nullptr);
        return std::move(output_);
    }

private:
    LuaVector<std::byte> output_;
    const BinaryChunkWriteLimits& limits_;
    LanguageProfile profile_;
    usize bufferBytes_ = 0;

    void bytes(std::span<const std::byte> value) {
        if (value.size() > limits_.maxOutputBytes || output_.size() > limits_.maxOutputBytes - value.size()) {
            throw BinaryChunkError("binary chunk output limit exceeded");
        }
        output_.insert(output_.end(), value.begin(), value.end());
    }

    void byte(u8 value) {
        const std::byte encoded{value};
        bytes(std::span(&encoded, static_cast<usize>(1)));
    }

    void u32Value(u32 value) {
        std::byte encoded[4];
        for (i32 index = 0; index < 4; ++index) {
            encoded[index] = std::byte((value >> (index * 8)) & 0xffu);
        }
        bytes(encoded);
    }

    void i32Value(i32 value) {
        u32Value(std::bit_cast<u32>(value));
    }

    void u64Value(u64 value) {
        std::byte encoded[8];
        for (i32 index = 0; index < 8; ++index) {
            encoded[index] = std::byte((value >> (index * 8)) & 0xffu);
        }
        bytes(encoded);
    }

    void size(usize value) {
        if (value > static_cast<usize>(std::numeric_limits<u32>::max())) {
            throw BinaryChunkError("binary chunk count exceeds format range");
        }
        u32Value(static_cast<u32>(value));
    }

    void maybeString(const GCString* string) {
        if (string == nullptr) {
            u32Value(std::numeric_limits<u32>::max());
            return;
        }
        size(string->getLength());
        bytes(std::as_bytes(std::span(string->c_str(), string->getLength())));
    }

    void constant(const Value& value) {
        if (value.isNil()) {
            byte(BinaryChunkFormat::NilConstantTag);
        } else if (value.isBoolean()) {
            byte(BinaryChunkFormat::BooleanConstantTag);
            byte(value.asBoolean() ? 1 : 0);
        } else if (value.isNumber()) {
            byte(BinaryChunkFormat::NumberConstantTag);
            u64Value(std::bit_cast<u64>(value.asNumber()));
        } else if (value.isInteger()) {
            byte(BinaryChunkFormat::IntegerConstantTag);
            u64Value(std::bit_cast<u64>(value.asInteger()));
        } else if (value.isString() && value.asString() != nullptr) {
            byte(BinaryChunkFormat::StringConstantTag);
            maybeString(value.asString());
        } else if (value.isUserdata() && isBuffer(value.asUserdata())) {
            const std::span<const std::byte> payload = bufferBytes(*value.asUserdata());
            if (payload.size() > limits_.maxBufferBytes || bufferBytes_ > limits_.maxBufferBytes - payload.size()) {
                throw BinaryChunkError("binary chunk buffer-byte limit exceeded");
            }
            bufferBytes_ += payload.size();
            byte(BinaryChunkFormat::BufferConstantTag);
            size(payload.size());
            bytes(payload);
        } else {
            throw BinaryChunkError("binary chunk contains an unsupported constant type");
        }
    }

    void proto(const Proto& function, usize depth, const GCString* inheritedSource) {
        if (depth > limits_.maxProtoDepth) {
            throw BinaryChunkError("binary chunk Proto nesting limit exceeded");
        }
        if (function.getLanguageProfile() != profile_) {
            throw BinaryChunkError("binary chunk Proto language profile mismatch");
        }

        const GCString* source = function.getSource();
        maybeString(source == inheritedSource ? nullptr : source);
        i32Value(function.getLineDefined());
        i32Value(function.getLastLineDefined());
        byte(function.getNumParams());
        byte(function.getVarargFlags());
        byte(function.getMaxStackSize());
        byte(function.getNumUpvalues());

        size(function.getInstructionCount());
        for (Instruction instruction : function.getCode()) {
            u32Value(instruction);
        }
        size(function.getConstantCount());
        for (usize index = 0; index < function.getConstantCount(); ++index) {
            constant(function.getConstant(index));
        }
        size(function.getSubProtoCount());
        for (usize index = 0; index < function.getSubProtoCount(); ++index) {
            proto(*function.getSubProto(index), depth + 1, source != nullptr ? source : inheritedSource);
        }
        size(function.getLineInfo().size());
        for (i32 line : function.getLineInfo()) {
            i32Value(line);
        }
        size(function.getLocVarCount());
        for (usize index = 0; index < function.getLocVarCount(); ++index) {
            const LocVar& local = function.getLocVar(index);
            maybeString(local.varname);
            i32Value(local.startpc);
            i32Value(local.endpc);
            i32Value(local.reg);
        }
        size(function.getUpvalueNameCount());
        for (usize index = 0; index < function.getUpvalueNameCount(); ++index) {
            maybeString(function.getUpvalueName(index));
        }
    }
};

class ChunkReader final {
public:
    ChunkReader(std::span<const std::byte> input, GlobalState& global, LanguageProfile expectedLanguageProfile,
                const ChunkReaderLimits& limits)
        : input_(input), global_(&global), limits_(limits), expectedLanguageProfile_(expectedLanguageProfile) {}

    [[nodiscard]] Proto* read() {
        if (input_.size() > limits_.maxInputBytes) {
            throw BinaryChunkError("binary chunk input limit exceeded");
        }
        readHeader();
        Proto* root = global_->getGC().createRoot<Proto>();
        try {
            readProto(*root, 1, nullptr);
            if (position_ != input_.size()) {
                throw BinaryChunkError("binary chunk has trailing data");
            }
            return root;
        } catch (...) {
            global_->getGC().removeRoot(root);
            throw;
        }
    }

private:
    std::span<const std::byte> input_;
    GlobalState* global_;
    const ChunkReaderLimits& limits_;
    LanguageProfile expectedLanguageProfile_;
    LanguageProfile languageProfile_ = LanguageProfile::Unspecified;
    usize position_ = 0;
    usize protoCount_ = 0;
    usize instructionCount_ = 0;
    usize constantCount_ = 0;
    usize stringBytes_ = 0;
    usize bufferBytes_ = 0;
    usize debugEntries_ = 0;

    static void consumeCount(usize count, usize& total, usize limit, const char* message) {
        if (count > limit || total > limit - count) {
            throw BinaryChunkError(message);
        }
        total += count;
    }

    void require(usize count) const {
        if (count > input_.size() || position_ > input_.size() - count) {
            throw BinaryChunkError("truncated binary chunk");
        }
    }

    [[nodiscard]] u8 readByte() {
        require(1);
        return std::to_integer<u8>(input_[position_++]);
    }

    [[nodiscard]] u32 readU32() {
        require(4);
        u32 value = 0;
        for (i32 index = 0; index < 4; ++index) {
            value |= static_cast<u32>(std::to_integer<u8>(input_[position_++])) << (index * 8);
        }
        return value;
    }

    [[nodiscard]] i32 readI32() {
        return std::bit_cast<i32>(readU32());
    }

    [[nodiscard]] u64 readU64() {
        require(8);
        u64 value = 0;
        for (i32 index = 0; index < 8; ++index) {
            value |= static_cast<u64>(std::to_integer<u8>(input_[position_++])) << (index * 8);
        }
        return value;
    }

    [[nodiscard]] usize readSize() {
        return static_cast<usize>(readU32());
    }

    void readHeader() {
        languageProfile_ = parsePortableHeader(input_);
        position_ = portableHeaderBytes;
        if (!isKnownLanguageProfile(expectedLanguageProfile_) || languageProfile_ != expectedLanguageProfile_) {
            throw BinaryChunkError("binary chunk language profile does not match runtime");
        }
    }

    [[nodiscard]] GCString* readMaybeString() {
        const u32 encodedLength = readU32();
        if (encodedLength == std::numeric_limits<u32>::max()) {
            return nullptr;
        }
        const usize length = static_cast<usize>(encodedLength);
        consumeCount(length, stringBytes_, limits_.maxStringBytes, "binary chunk string-byte limit exceeded");
        require(length);
        const char* bytes = reinterpret_cast<const char*>(input_.data() + position_);
        GCString* string = global_->getStringPool().intern(bytes, length);
        position_ += length;
        return string;
    }

    void readConstant(Proto& proto) {
        switch (readByte()) {
        case BinaryChunkFormat::NilConstantTag:
            (void)proto.appendConstantSlot(Value());
            return;
        case BinaryChunkFormat::BooleanConstantTag: {
            const u8 value = readByte();
            if (value > 1) {
                throw BinaryChunkError("binary chunk contains an invalid boolean constant");
            }
            (void)proto.appendConstantSlot(Value(value != 0));
            return;
        }
        case BinaryChunkFormat::NumberConstantTag:
            (void)proto.appendConstantSlot(Value(std::bit_cast<LuaNumber>(readU64())));
            return;
        case BinaryChunkFormat::IntegerConstantTag:
            (void)proto.appendConstantSlot(Value(std::bit_cast<LuaInteger>(readU64())));
            return;
        case BinaryChunkFormat::StringConstantTag:
            (void)proto.appendConstantSlot(Value(readMaybeString()));
            return;
        case BinaryChunkFormat::BufferConstantTag: {
            const usize length = readSize();
            consumeCount(length, bufferBytes_, limits_.maxBufferBytes, "binary chunk buffer-byte limit exceeded");
            require(length);
            Userdata* buffer = global_->getGC().createRoot<Userdata>(length);
            initializeBuffer(*buffer);
            std::copy_n(input_.data() + static_cast<std::ptrdiff_t>(position_), length,
                        mutableBufferBytes(*buffer).begin());
            position_ += length;
            try {
                (void)proto.appendConstantSlot(Value(buffer));
            } catch (...) {
                global_->getGC().removeRoot(buffer);
                throw;
            }
            global_->getGC().removeRoot(buffer);
            return;
        }
        default:
            throw BinaryChunkError("binary chunk contains an unsupported constant tag");
        }
    }

    void readProto(Proto& proto, usize depth, GCString* inheritedSource) {
        if (depth > limits_.maxProtoDepth) {
            throw BinaryChunkError("binary chunk Proto depth limit exceeded");
        }
        if (++protoCount_ > limits_.maxProtoCount) {
            throw BinaryChunkError("binary chunk Proto count limit exceeded");
        }
        proto.setLanguageProfile(languageProfile_);
        GCString* source = readMaybeString();
        proto.setSource(source != nullptr ? source : inheritedSource);
        proto.setLineDefined(readI32());
        proto.setLastLineDefined(readI32());
        proto.setNumParams(readByte());
        proto.setVarargFlags(readByte());
        proto.setMaxStackSize(readByte());
        proto.setNumUpvalues(readByte());

        const usize instructionCount = readSize();
        consumeCount(instructionCount, instructionCount_, limits_.maxInstructionCount,
                     "binary chunk instruction limit exceeded");
        for (usize index = 0; index < instructionCount; ++index) {
            proto.addInstruction(readU32());
        }

        const usize constantCount = readSize();
        consumeCount(constantCount, constantCount_, limits_.maxConstantCount, "binary chunk constant limit exceeded");
        for (usize index = 0; index < constantCount; ++index) {
            readConstant(proto);
        }

        const usize subProtoCount = readSize();
        if (subProtoCount > limits_.maxProtoCount - protoCount_) {
            throw BinaryChunkError("binary chunk Proto count limit exceeded");
        }
        for (usize index = 0; index < subProtoCount; ++index) {
            Proto* child = global_->getGC().createRoot<Proto>();
            try {
                readProto(*child, depth + 1, proto.getSource());
                proto.addProto(child);
            } catch (...) {
                global_->getGC().removeRoot(child);
                throw;
            }
            global_->getGC().removeRoot(child);
        }

        const usize lineInfoCount = readSize();
        consumeCount(lineInfoCount, debugEntries_, limits_.maxDebugEntries, "binary chunk debug-entry limit exceeded");
        for (usize index = 0; index < lineInfoCount; ++index) {
            proto.addLineInfo(readI32());
        }

        const usize localCount = readSize();
        consumeCount(localCount, debugEntries_, limits_.maxDebugEntries, "binary chunk debug-entry limit exceeded");
        for (usize index = 0; index < localCount; ++index) {
            GCString* name = readMaybeString();
            const i32 start = readI32();
            const i32 end = readI32();
            const i32 registerIndex = readI32();
            proto.addLocVar(name, start, end, registerIndex);
        }

        const usize upvalueNameCount = readSize();
        consumeCount(upvalueNameCount, debugEntries_, limits_.maxDebugEntries,
                     "binary chunk debug-entry limit exceeded");
        for (usize index = 0; index < upvalueNameCount; ++index) {
            proto.addUpvalueName(readMaybeString());
        }
    }
};

} // namespace

LanguageProfile inspectBinaryChunkLanguageProfile(std::span<const std::byte> input) {
    return parsePortableHeader(input);
}

LuaVector<std::byte> writeBinaryChunk(const Proto& root, GlobalState& global, const BinaryChunkWriteLimits& limits) {
    return ChunkWriter(global, limits, root.getLanguageProfile()).write(root);
}

Proto* readBinaryChunk(std::span<const std::byte> input, GlobalState& global, LanguageProfile expectedLanguageProfile,
                       const ChunkReaderLimits& limits) {
    return ChunkReader(input, global, expectedLanguageProfile, limits).read();
}

} // namespace Lua
