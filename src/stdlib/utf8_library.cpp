#include "stdlib/utf8_library.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/library_install.hpp"
#include "stdlib/native_call.hpp"
#include "stdlib/utf8_utils.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <limits>
#include <utility>

namespace luax::core {
namespace {

[[noreturn]] void fail(StrView operation, StrView detail) {
    throw RuntimeError("utf8." + OwnedStr(operation) + ": " + OwnedStr(detail));
}

StrView stringArgument(const NativeArgumentReader& arguments, usize index, StrView operation) {
    if (index >= arguments.size() || !arguments.value(index).isString())
        fail(operation, "string expected");
    const StrView text = arguments.value(index).asString()->view();
    if (text.size() >= static_cast<usize>(std::numeric_limits<LuaInteger>::max()))
        fail(operation, "string too large");
    return text;
}

LuaInteger integerArgument(const NativeArgumentReader& arguments, usize index, StrView operation) {
    if (index >= arguments.size() || !arguments.value(index).isInteger())
        fail(operation, "integer expected");
    return arguments.value(index).asInteger();
}

LuaInteger optionalInteger(const NativeArgumentReader& arguments, usize index, LuaInteger fallback, StrView operation) {
    return index >= arguments.size() || arguments.value(index).isNil() ? fallback
                                                                       : integerArgument(arguments, index, operation);
}

LuaInteger relativePosition(LuaInteger position, usize size) {
    return position < 0 ? static_cast<LuaInteger>(size) + position + 1 : position;
}

struct Range {
    usize first;
    usize end;
};

Range byteRange(const NativeArgumentReader& arguments, StrView text, StrView operation, bool singleDefault) {
    const LuaInteger first = relativePosition(optionalInteger(arguments, 1, 1, operation), text.size());
    const LuaInteger last =
        relativePosition(optionalInteger(arguments, 2, singleDefault ? first : -1, operation), text.size());
    if (first < 1 || first > static_cast<LuaInteger>(text.size()) + 1 || last < 0 ||
        last > static_cast<LuaInteger>(text.size()))
        fail(operation, "byte position out of range");
    return {static_cast<usize>(first - 1), static_cast<usize>(last)};
}

bool decode(NativeCallFrame& frame, StrView text, usize position, utf8::Decoded& result) {
    frame.consumeNativeWork();
    return utf8::decode(text, position, result);
}

void requireValid(NativeCallFrame& frame, StrView text, StrView operation) {
    for (usize position = 0; position < text.size();) {
        utf8::Decoded decoded;
        if (!decode(frame, text, position, decoded))
            fail(operation, "invalid UTF-8 sequence");
        position += decoded.width;
    }
}

void utf8Validate(NativeCallFrame& frame) {
    const StrView text = stringArgument(frame.arguments(), 0, "validate");
    for (usize position = 0; position < text.size();) {
        utf8::Decoded decoded;
        if (!decode(frame, text, position, decoded)) {
            frame.results().addBoolean(false);
            frame.results().addInteger(static_cast<LuaInteger>(position + 1));
            return;
        }
        position += decoded.width;
    }
    frame.results().addBoolean(true);
}

void utf8Len(NativeCallFrame& frame) {
    const StrView text = stringArgument(frame.arguments(), 0, "len");
    const Range range = byteRange(frame.arguments(), text, "len", false);
    LuaInteger count = 0;
    for (usize position = range.first; position < range.end;) {
        utf8::Decoded decoded;
        if (!decode(frame, text, position, decoded)) {
            frame.results().addNil();
            frame.results().addInteger(static_cast<LuaInteger>(position + 1));
            return;
        }
        position += decoded.width;
        ++count;
    }
    frame.results().addInteger(count);
}

void utf8Char(NativeCallFrame& frame) {
    auto output = frame.makeByteBuffer();
    for (usize index = 0; index < frame.arguments().size(); ++index) {
        frame.consumeNativeWork();
        const LuaInteger value = integerArgument(frame.arguments(), index, "char");
        if (value < 0 || value > 0x10ffff || !utf8::isScalar(static_cast<u32>(value)))
            fail("char", "invalid Unicode scalar");
        luax::Arr<char, 4> bytes{};
        const usize size = utf8::encode(static_cast<u32>(value), bytes.data());
        if (size > frame.stringOutputLimit() - output.size())
            fail("char", "string output limit exceeded");
        output.insert(output.end(), bytes.data(), bytes.data() + size);
    }
    frame.results().addString(StrView(output.data(), output.size()));
}

void utf8Codepoint(NativeCallFrame& frame) {
    const StrView text = stringArgument(frame.arguments(), 0, "codepoint");
    const Range range = byteRange(frame.arguments(), text, "codepoint", true);
    for (usize position = range.first; position < range.end;) {
        utf8::Decoded decoded;
        if (!decode(frame, text, position, decoded))
            fail("codepoint", "invalid UTF-8 sequence");
        if (frame.results().size() >= frame.resultLimit())
            fail("codepoint", "result limit exceeded");
        frame.results().addInteger(static_cast<LuaInteger>(decoded.codepoint));
        position += decoded.width;
    }
}

void utf8CodesIterator(NativeCallFrame& frame) {
    const StrView text = stringArgument(frame.arguments(), 0, "codes iterator");
    const LuaInteger previous = integerArgument(frame.arguments(), 1, "codes iterator");
    if (previous < 0 || previous > static_cast<LuaInteger>(text.size()) + 1)
        fail("codes iterator", "invalid control position");
    usize position = 0;
    if (previous > 0) {
        position = static_cast<usize>(previous - 1);
        if (position == text.size())
            return;
        utf8::Decoded decoded;
        if (!decode(frame, text, position, decoded))
            fail("codes iterator", "invalid UTF-8 sequence");
        position += decoded.width;
    }
    if (position >= text.size())
        return;
    utf8::Decoded decoded;
    if (!decode(frame, text, position, decoded))
        fail("codes iterator", "invalid UTF-8 sequence");
    frame.results().addInteger(static_cast<LuaInteger>(position + 1));
    frame.results().addInteger(static_cast<LuaInteger>(decoded.codepoint));
}

void utf8Codes(NativeCallFrame& frame) {
    [[maybe_unused]] const StrView text = stringArgument(frame.arguments(), 0, "codes");
    frame.results().addNativeFunction(utf8CodesIterator);
    frame.results().addValue(frame.arguments().value(0));
    frame.results().addInteger(0);
}

void utf8Offset(NativeCallFrame& frame) {
    const StrView text = stringArgument(frame.arguments(), 0, "offset");
    LuaInteger count = integerArgument(frame.arguments(), 1, "offset");
    const LuaInteger defaultPosition = count < 0 ? static_cast<LuaInteger>(text.size()) + 1 : 1;
    const LuaInteger initial =
        relativePosition(optionalInteger(frame.arguments(), 2, defaultPosition, "offset"), text.size());
    if (initial < 1 || initial > static_cast<LuaInteger>(text.size()) + 1)
        fail("offset", "byte position out of range");
    requireValid(frame, text, "offset");
    usize position = static_cast<usize>(initial - 1);
    const auto continuation = [&](usize at) { return (static_cast<u8>(text[at]) & 0xc0U) == 0x80U; };
    if (count == 0) {
        while (position > 0 && position < text.size() && continuation(position)) {
            frame.consumeNativeWork();
            --position;
        }
    } else {
        if (position < text.size() && continuation(position))
            fail("offset", "initial position is a continuation byte");
        if (count > 0) {
            --count;
            while (count > 0 && position < text.size()) {
                utf8::Decoded decoded;
                if (!decode(frame, text, position, decoded))
                    fail("offset", "invalid UTF-8 sequence");
                position += decoded.width;
                --count;
            }
        } else {
            while (count < 0 && position > 0) {
                do {
                    frame.consumeNativeWork();
                    --position;
                } while (position > 0 && continuation(position));
                ++count;
            }
        }
        if (count != 0) {
            frame.results().addNil();
            return;
        }
    }
    frame.results().addInteger(static_cast<LuaInteger>(position + 1));
}

constexpr luax::Arr<std::pair<StrView, NativeFunction>, 6> Functions{{
    {"validate", utf8Validate},
    {"len", utf8Len},
    {"char", utf8Char},
    {"codepoint", utf8Codepoint},
    {"codes", utf8Codes},
    {"offset", utf8Offset},
}};

} // 命名空间

void installUtf8Library(LuaState& state, Table& environment) {
    installNativeLibrary(state, environment, "utf8", Functions);
}

} // 命名空间 luax::core
