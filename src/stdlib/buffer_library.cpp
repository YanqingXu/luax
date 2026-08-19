/** @file buffer_library.cpp @brief Typed deterministic binary-buffer standard library. */

#include "stdlib/buffer_library.hpp"

#include "common/lua_error.hpp"
#include "core/buffer.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_call.hpp"
#include "stdlib/native_function.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>

namespace Lua {
namespace {

void requireArguments(const NativeArgumentReader& arguments, usize count, StrView name) {
    if (arguments.size() < count) {
        throw RuntimeError("buffer." + Str(name) + ": missing argument");
    }
}

[[nodiscard]] LuaInteger strictInteger(const NativeArgumentReader& arguments, usize index, StrView name) {
    const Value& value = arguments.value(index);
    if (!value.isInteger()) {
        throw RuntimeError(badArgumentMessage(index, "buffer." + Str(name), "integer expected"));
    }
    return value.asInteger();
}

[[nodiscard]] Userdata& strictBuffer(const NativeArgumentReader& arguments, usize index, StrView name) {
    const Value& value = arguments.value(index);
    if (!value.isUserdata() || !isBuffer(value.asUserdata())) {
        throw RuntimeError(badArgumentMessage(index, "buffer." + Str(name), "buffer expected"));
    }
    return *value.asUserdata();
}

[[nodiscard]] usize checkedSize(LuaInteger value, usize limit, StrView name) {
    if (value < 0 || static_cast<u64>(value) > static_cast<u64>(limit)) {
        throw RuntimeError("buffer." + Str(name) + ": size is negative or exceeds the buffer byte limit");
    }
    return static_cast<usize>(value);
}

[[nodiscard]] usize checkedOffset(LuaInteger value, usize size, usize width, StrView name) {
    if (value < 0 || static_cast<u64>(value) > static_cast<u64>(size)) {
        throw RuntimeError("buffer." + Str(name) + ": offset out of bounds");
    }
    const usize offset = static_cast<usize>(value);
    if (width > size - offset) {
        throw RuntimeError("buffer." + Str(name) + ": access out of bounds");
    }
    return offset;
}

template <typename UInt> [[nodiscard]] UInt readLittle(std::span<const std::byte> bytes, usize offset) noexcept {
    static_assert(std::is_unsigned_v<UInt>);
    UInt value = 0;
    for (usize index = 0; index < sizeof(UInt); ++index) {
        value |= static_cast<UInt>(std::to_integer<u8>(bytes[offset + index])) << (index * 8U);
    }
    return value;
}

template <typename UInt> void writeLittle(std::span<std::byte> bytes, usize offset, UInt value) noexcept {
    static_assert(std::is_unsigned_v<UInt>);
    for (usize index = 0; index < sizeof(UInt); ++index) {
        bytes[offset + index] = static_cast<std::byte>((value >> (index * 8U)) & static_cast<UInt>(0xffU));
    }
}

template <typename UInt> void readUnsigned(NativeCallFrame& frame, StrView name) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, name);
    const Userdata& buffer = strictBuffer(arguments, 0, name);
    const auto bytes = bufferBytes(buffer);
    const usize offset = checkedOffset(strictInteger(arguments, 1, name), bytes.size(), sizeof(UInt), name);
    frame.consumeNativeWork(sizeof(UInt));
    frame.results().addInteger(static_cast<LuaInteger>(readLittle<UInt>(bytes, offset)));
}

template <typename Signed> void readSigned(NativeCallFrame& frame, StrView name) {
    using UInt = std::make_unsigned_t<Signed>;
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, name);
    const Userdata& buffer = strictBuffer(arguments, 0, name);
    const auto bytes = bufferBytes(buffer);
    const usize offset = checkedOffset(strictInteger(arguments, 1, name), bytes.size(), sizeof(UInt), name);
    frame.consumeNativeWork(sizeof(UInt));
    frame.results().addInteger(static_cast<LuaInteger>(std::bit_cast<Signed>(readLittle<UInt>(bytes, offset))));
}

template <typename UInt> void writeInteger(NativeCallFrame& frame, StrView name) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 3, name);
    Userdata& buffer = strictBuffer(arguments, 0, name);
    auto bytes = mutableBufferBytes(buffer);
    const usize offset = checkedOffset(strictInteger(arguments, 1, name), bytes.size(), sizeof(UInt), name);
    const LuaInteger input = strictInteger(arguments, 2, name);
    frame.consumeNativeWork(sizeof(UInt));
    writeLittle<UInt>(bytes, offset, static_cast<UInt>(input));
}

template <typename Float, typename UInt> void readFloat(NativeCallFrame& frame, StrView name) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 2, name);
    const Userdata& buffer = strictBuffer(arguments, 0, name);
    const auto bytes = bufferBytes(buffer);
    const usize offset = checkedOffset(strictInteger(arguments, 1, name), bytes.size(), sizeof(UInt), name);
    frame.consumeNativeWork(sizeof(UInt));
    frame.results().addNumber(static_cast<LuaNumber>(std::bit_cast<Float>(readLittle<UInt>(bytes, offset))));
}

template <typename Float, typename UInt> void writeFloat(NativeCallFrame& frame, StrView name) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 3, name);
    Userdata& buffer = strictBuffer(arguments, 0, name);
    if (!arguments.value(2).isNumber()) {
        throw RuntimeError(badArgumentMessage(2, "buffer." + Str(name), "number expected"));
    }
    auto bytes = mutableBufferBytes(buffer);
    const usize offset = checkedOffset(strictInteger(arguments, 1, name), bytes.size(), sizeof(UInt), name);
    const Float value = static_cast<Float>(arguments.value(2).asNumber());
    frame.consumeNativeWork(sizeof(UInt));
    writeLittle<UInt>(bytes, offset, std::bit_cast<UInt>(value));
}

void bufferCreate(NativeCallFrame& frame) {
    requireArguments(frame.arguments(), 1, "create");
    const usize size = checkedSize(strictInteger(frame.arguments(), 0, "create"), frame.bufferByteLimit(), "create");
    frame.consumeNativeWork(size);
    [[maybe_unused]] Userdata& result = frame.results().addBuffer(size);
}

void bufferFromString(NativeCallFrame& frame) {
    requireArguments(frame.arguments(), 1, "fromstring");
    const Value& value = frame.arguments().value(0);
    if (!value.isString() || value.asString() == nullptr) {
        throw RuntimeError(badArgumentMessage(0, "buffer.fromstring", "string expected"));
    }
    const StrView text = value.asString()->view();
    if (text.size() > frame.bufferByteLimit()) {
        throw RuntimeError("buffer.fromstring: buffer byte limit exceeded");
    }
    frame.consumeNativeWork(text.size());
    const auto* data = reinterpret_cast<const std::byte*>(text.data());
    [[maybe_unused]] Userdata& result = frame.results().addBuffer(std::span<const std::byte>(data, text.size()));
}

void bufferToString(NativeCallFrame& frame) {
    requireArguments(frame.arguments(), 1, "tostring");
    const auto bytes = bufferBytes(strictBuffer(frame.arguments(), 0, "tostring"));
    if (bytes.size() > frame.stringOutputLimit()) {
        throw RuntimeError("buffer.tostring: string output limit exceeded");
    }
    frame.consumeNativeWork(bytes.size());
    frame.results().addString(StrView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

void bufferLen(NativeCallFrame& frame) {
    requireArguments(frame.arguments(), 1, "len");
    const usize size = bufferBytes(strictBuffer(frame.arguments(), 0, "len")).size();
    if (size > static_cast<usize>(std::numeric_limits<LuaInteger>::max())) {
        throw RuntimeError("buffer.len: size out of integer range");
    }
    frame.results().addInteger(static_cast<LuaInteger>(size));
}

void bufferReadU8(NativeCallFrame& frame) {
    readUnsigned<u8>(frame, "readu8");
}
void bufferReadI8(NativeCallFrame& frame) {
    readSigned<i8>(frame, "readi8");
}
void bufferReadU16(NativeCallFrame& frame) {
    readUnsigned<u16>(frame, "readu16");
}
void bufferReadI16(NativeCallFrame& frame) {
    readSigned<i16>(frame, "readi16");
}
void bufferReadU32(NativeCallFrame& frame) {
    readUnsigned<u32>(frame, "readu32");
}
void bufferReadI32(NativeCallFrame& frame) {
    readSigned<i32>(frame, "readi32");
}
void bufferReadI64(NativeCallFrame& frame) {
    readSigned<i64>(frame, "readi64");
}
void bufferReadF32(NativeCallFrame& frame) {
    readFloat<float, u32>(frame, "readf32");
}
void bufferReadF64(NativeCallFrame& frame) {
    readFloat<double, u64>(frame, "readf64");
}
void bufferWriteU8(NativeCallFrame& frame) {
    writeInteger<u8>(frame, "writeu8");
}
void bufferWriteI8(NativeCallFrame& frame) {
    writeInteger<u8>(frame, "writei8");
}
void bufferWriteU16(NativeCallFrame& frame) {
    writeInteger<u16>(frame, "writeu16");
}
void bufferWriteI16(NativeCallFrame& frame) {
    writeInteger<u16>(frame, "writei16");
}
void bufferWriteU32(NativeCallFrame& frame) {
    writeInteger<u32>(frame, "writeu32");
}
void bufferWriteI32(NativeCallFrame& frame) {
    writeInteger<u32>(frame, "writei32");
}
void bufferWriteI64(NativeCallFrame& frame) {
    writeInteger<u64>(frame, "writei64");
}
void bufferWriteF32(NativeCallFrame& frame) {
    writeFloat<float, u32>(frame, "writef32");
}
void bufferWriteF64(NativeCallFrame& frame) {
    writeFloat<double, u64>(frame, "writef64");
}

void bufferCopy(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 3, "copy");
    Userdata& target = strictBuffer(arguments, 0, "copy");
    const LuaInteger targetOffsetValue = strictInteger(arguments, 1, "copy");
    Userdata& source = strictBuffer(arguments, 2, "copy");
    const auto sourceBytes = bufferBytes(source);
    const LuaInteger sourceOffsetValue = arguments.size() >= 4 ? strictInteger(arguments, 3, "copy") : 0;
    const usize sourceOffset = checkedOffset(sourceOffsetValue, sourceBytes.size(), 0, "copy");
    const usize count = arguments.size() >= 5
                            ? checkedSize(strictInteger(arguments, 4, "copy"), sourceBytes.size(), "copy")
                            : sourceBytes.size() - sourceOffset;
    if (count > sourceBytes.size() - sourceOffset) {
        throw RuntimeError("buffer.copy: source range out of bounds");
    }
    auto targetBytes = mutableBufferBytes(target);
    const usize targetOffset = checkedOffset(targetOffsetValue, targetBytes.size(), count, "copy");
    frame.consumeNativeWork(count);
    std::memmove(targetBytes.data() + targetOffset, sourceBytes.data() + sourceOffset, count);
}

void bufferFill(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    requireArguments(arguments, 3, "fill");
    Userdata& buffer = strictBuffer(arguments, 0, "fill");
    auto bytes = mutableBufferBytes(buffer);
    const usize offset = checkedOffset(strictInteger(arguments, 1, "fill"), bytes.size(), 0, "fill");
    const LuaInteger byte = strictInteger(arguments, 2, "fill");
    if (byte < 0 || byte > 255) {
        throw RuntimeError("buffer.fill: byte value out of range");
    }
    const usize count = arguments.size() >= 4 ? checkedSize(strictInteger(arguments, 3, "fill"), bytes.size(), "fill")
                                              : bytes.size() - offset;
    if (count > bytes.size() - offset) {
        throw RuntimeError("buffer.fill: range out of bounds");
    }
    frame.consumeNativeWork(count);
    std::memset(bytes.data() + offset, static_cast<int>(byte), count);
}

constexpr std::array<std::pair<StrView, NativeFunction>, 24> BufferFunctions{{
    {"create", bufferCreate},     {"fromstring", bufferFromString},
    {"tostring", bufferToString}, {"len", bufferLen},
    {"readu8", bufferReadU8},     {"readi8", bufferReadI8},
    {"readu16", bufferReadU16},   {"readi16", bufferReadI16},
    {"readu32", bufferReadU32},   {"readi32", bufferReadI32},
    {"readi64", bufferReadI64},   {"readf32", bufferReadF32},
    {"readf64", bufferReadF64},   {"writeu8", bufferWriteU8},
    {"writei8", bufferWriteI8},   {"writeu16", bufferWriteU16},
    {"writei16", bufferWriteI16}, {"writeu32", bufferWriteU32},
    {"writei32", bufferWriteI32}, {"writei64", bufferWriteI64},
    {"writef32", bufferWriteF32}, {"writef64", bufferWriteF64},
    {"copy", bufferCopy},         {"fill", bufferFill},
}};

void registerFunction(LuaState& state, Table& environment, Table& library, StrView name, NativeFunction callback) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Function* function = gc.createRoot<Function>(callback);
    try {
        function->setEnv(&environment);
        library.set(Value(global.getStringPool().intern(name)), Value(function));
    } catch (...) {
        gc.removeRoot(function);
        throw;
    }
    gc.removeRoot(function);
}

} // namespace

void installBufferLibrary(LuaState& state, Table& environment) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        environment.set(Value(global.getStringPool().intern("buffer")), Value(library));
        for (const auto& [name, callback] : BufferFunctions) {
            registerFunction(state, environment, *library, name, callback);
        }
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);
}

} // namespace Lua
