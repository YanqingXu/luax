#include "stdlib/codec_library.hpp"

#include "common/lua_error.hpp"
#include "core/buffer.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/library_install.hpp"
#include "stdlib/native_call.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <span>
#include <utility>

namespace luax::core {
namespace {

[[noreturn]] void fail(StrView operation, StrView detail) {
    throw RuntimeError("codec." + OwnedStr(operation) + ": " + OwnedStr(detail));
}

StrView input(NativeCallFrame& frame, StrView operation, bool allowBuffer) {
    const auto& arguments = frame.arguments();
    if (arguments.size() < 1)
        fail(operation, "missing argument");
    const Value& value = arguments.value(0);
    if (value.isString())
        return value.asString()->view();
    if (allowBuffer && value.isUserdata() && isBuffer(value.asUserdata())) {
        const auto bytes = bufferBytes(*value.asUserdata());
        return StrView(reinterpret_cast<luax::CharPtr>(bytes.data()), bytes.size());
    }
    fail(operation, allowBuffer ? "string or buffer expected" : "string expected");
}

int hexDigit(char character) noexcept {
    if (character >= '0' && character <= '9')
        return character - '0';
    if (character >= 'a' && character <= 'f')
        return character - 'a' + 10;
    if (character >= 'A' && character <= 'F')
        return character - 'A' + 10;
    return -1;
}

void hexEncode(NativeCallFrame& frame) {
    const StrView source = input(frame, "hexencode", true);
    if (source.size() > frame.stringOutputLimit() / 2)
        fail("hexencode", "string output limit exceeded");
    auto output = frame.makeByteBuffer();
    output.resize(source.size() * 2);
    constexpr char digits[] = "0123456789abcdef";
    for (usize index = 0; index < source.size(); ++index) {
        frame.consumeNativeWork();
        const auto byte = static_cast<u8>(source[index]);
        output[index * 2] = digits[byte >> 4U];
        output[index * 2 + 1] = digits[byte & 15U];
    }
    frame.results().addString(StrView(output.data(), output.size()));
}

void hexDecode(NativeCallFrame& frame) {
    const StrView source = input(frame, "hexdecode", false);
    if (source.size() % 2 != 0)
        fail("hexdecode", "even input length required");
    if (source.size() / 2 > frame.bufferByteLimit())
        fail("hexdecode", "buffer byte limit exceeded");
    for (const char character : source) {
        frame.consumeNativeWork();
        if (hexDigit(character) < 0)
            fail("hexdecode", "invalid hexadecimal character");
    }
    Userdata& result = frame.results().addBuffer(source.size() / 2);
    const auto output = mutableBufferBytes(result);
    for (usize index = 0; index < output.size(); ++index) {
        frame.consumeNativeWork();
        output[index] = static_cast<std::byte>((hexDigit(source[index * 2]) << 4) | hexDigit(source[index * 2 + 1]));
    }
}

constexpr StrView StandardAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr StrView UrlAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

int base64Digit(char character, bool url) noexcept {
    if (character >= 'A' && character <= 'Z')
        return character - 'A';
    if (character >= 'a' && character <= 'z')
        return character - 'a' + 26;
    if (character >= '0' && character <= '9')
        return character - '0' + 52;
    if (character == (url ? '-' : '+'))
        return 62;
    if (character == (url ? '_' : '/'))
        return 63;
    return -1;
}

void base64Encode(NativeCallFrame& frame, bool url) {
    const StrView operation = url ? "base64urlencode" : "base64encode";
    const StrView source = input(frame, operation, true);
    const usize groups = source.size() / 3;
    const usize remainder = source.size() % 3;
    const usize tail = remainder == 0 ? 0 : (url ? remainder + 1 : 4);
    const usize limit = frame.stringOutputLimit();
    if (groups > limit / 4 || tail > limit - groups * 4)
        fail(operation, "string output limit exceeded");
    auto output = frame.makeByteBuffer();
    output.resize(groups * 4 + tail);
    const StrView alphabet = url ? UrlAlphabet : StandardAlphabet;
    usize cursor = 0;
    for (usize index = 0; index < source.size();) {
        frame.consumeNativeWork();
        const usize available = source.size() - index;
        const u32 first = static_cast<u8>(source[index++]);
        const u32 second = available > 1 ? static_cast<u8>(source[index++]) : 0;
        const u32 third = available > 2 ? static_cast<u8>(source[index++]) : 0;
        output[cursor++] = alphabet[first >> 2U];
        output[cursor++] = alphabet[((first & 3U) << 4U) | (second >> 4U)];
        if (available > 1)
            output[cursor++] = alphabet[((second & 15U) << 2U) | (third >> 6U)];
        else if (!url)
            output[cursor++] = '=';
        if (available > 2)
            output[cursor++] = alphabet[third & 63U];
        else if (!url)
            output[cursor++] = '=';
    }
    frame.results().addString(StrView(output.data(), output.size()));
}

struct DecodedGroup {
    u32 bits;
    usize bytes;
};

DecodedGroup decodeGroup(StrView source, usize position, bool url, StrView operation) {
    const usize available = source.size() - position;
    const usize count = available < 4 ? available : 4;
    const int first = base64Digit(source[position], url);
    const int second = count >= 2 ? base64Digit(source[position + 1], url) : -1;
    if (first < 0 || second < 0)
        fail(operation, "invalid Base64 character");
    const u32 leading = (static_cast<u32>(first) << 18U) | (static_cast<u32>(second) << 12U);
    if (count == 2 || source[position + 2] == '=') {
        if ((!url && (count != 4 || source[position + 2] != '=' || source[position + 3] != '=')) ||
            (url && count != 2) || available > 4 || (second & 15) != 0)
            fail(operation, "noncanonical Base64 tail or padding");
        return {leading, 1};
    }
    const int third = base64Digit(source[position + 2], url);
    if (third < 0)
        fail(operation, "invalid Base64 character");
    const u32 middle = leading | (static_cast<u32>(third) << 6U);
    if (count == 3 || source[position + 3] == '=') {
        if ((!url && (count != 4 || source[position + 3] != '=')) || (url && count != 3) || available > 4 ||
            (third & 3) != 0)
            fail(operation, "noncanonical Base64 tail or padding");
        return {middle, 2};
    }
    const int fourth = base64Digit(source[position + 3], url);
    if (fourth < 0)
        fail(operation, "invalid Base64 character");
    return {middle | static_cast<u32>(fourth), 3};
}

void base64Decode(NativeCallFrame& frame, bool url) {
    const StrView operation = url ? "base64urldecode" : "base64decode";
    const StrView source = input(frame, operation, false);
    if ((!url && source.size() % 4 != 0) || (url && source.size() % 4 == 1))
        fail(operation, "invalid Base64 length");
    usize size = 0;
    for (usize position = 0; position < source.size(); position += 4) {
        frame.consumeNativeWork();
        const DecodedGroup group = decodeGroup(source, position, url, operation);
        if (group.bytes > frame.bufferByteLimit() - size)
            fail(operation, "buffer byte limit exceeded");
        size += group.bytes;
    }
    Userdata& result = frame.results().addBuffer(size);
    const auto output = mutableBufferBytes(result);
    usize cursor = 0;
    for (usize position = 0; position < source.size(); position += 4) {
        frame.consumeNativeWork();
        const DecodedGroup group = decodeGroup(source, position, url, operation);
        output[cursor++] = static_cast<std::byte>((group.bits >> 16U) & 255U);
        if (group.bytes > 1)
            output[cursor++] = static_cast<std::byte>((group.bits >> 8U) & 255U);
        if (group.bytes > 2)
            output[cursor++] = static_cast<std::byte>(group.bits & 255U);
    }
}

void encodeStandard(NativeCallFrame& frame) {
    base64Encode(frame, false);
}
void decodeStandard(NativeCallFrame& frame) {
    base64Decode(frame, false);
}
void encodeUrl(NativeCallFrame& frame) {
    base64Encode(frame, true);
}
void decodeUrl(NativeCallFrame& frame) {
    base64Decode(frame, true);
}

constexpr luax::Arr<std::pair<StrView, NativeFunction>, 6> Functions{{
    {"hexencode", hexEncode},
    {"hexdecode", hexDecode},
    {"base64encode", encodeStandard},
    {"base64decode", decodeStandard},
    {"base64urlencode", encodeUrl},
    {"base64urldecode", decodeUrl},
}};

} // 命名空间

void installCodecLibrary(LuaState& state, Table& environment) {
    installNativeLibrary(state, environment, "codec", Functions);
}

} // 命名空间 luax::core
