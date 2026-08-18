/**
 * @file string_library.cpp
 * @brief Strict-profile deterministic string library built on typed native frames.
 */

#include "stdlib/string_library.hpp"

#include "common/lua_error.hpp"
#include "common/number_conversion.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_call.hpp"
#include "stdlib/native_function.hpp"
#include "vm/numeric_semantics.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <limits>
#include <utility>

namespace Lua {
namespace {

constexpr usize MaxCaptures = 32;
constexpr usize MaxPatternRecursion = 200;
constexpr char PatternEscape = '%';
constexpr ptrdiff_t CaptureUnfinished = -1;
constexpr ptrdiff_t CapturePosition = -2;

[[noreturn]] void argumentError(usize index, StrView functionName, StrView detail) {
    throw RuntimeError(badArgumentMessage(index, functionName, detail));
}

void requireArguments(const NativeArgumentReader& arguments, usize count, StrView name) {
    if (arguments.size() < count) {
        throw RuntimeError("string." + Str(name) + ": missing argument");
    }
}

[[nodiscard]] StrView stringArgument(const NativeArgumentReader& arguments, usize index, StrView name) {
    requireArguments(arguments, index + 1, name);
    const Value& value = arguments.value(index);
    if (!value.isString() || value.asString() == nullptr) {
        argumentError(index, "string." + Str(name), "string expected");
    }
    return value.asString()->view();
}

[[nodiscard]] LuaInteger integerArgument(const NativeArgumentReader& arguments, usize index, StrView name) {
    requireArguments(arguments, index + 1, name);
    if (const Opt<LuaInteger> value = arguments.value(index).tryGetExactInteger()) {
        return *value;
    }
    argumentError(index, "string." + Str(name), "integer expected");
}

[[nodiscard]] bool truthy(const Value& value) noexcept {
    return !value.isNil() && (!value.isBoolean() || value.asBoolean());
}

[[nodiscard]] Str valueString(const Value& value, usize index, StrView name) {
    if (value.isString() && value.asString() != nullptr) {
        return Str(value.asString()->view());
    }
    if (value.isInteger()) {
        std::array<char, 32> buffer{};
        const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value.asInteger());
        if (result.ec != std::errc{}) {
            throw RuntimeError("string." + Str(name) + ": integer formatting failed");
        }
        return Str(buffer.data(), result.ptr);
    }
    if (value.isNumber()) {
        return luaNumberToString(value.asNumber());
    }
    argumentError(index, "string." + Str(name), "string expected");
}

class StringOutput final {
public:
    StringOutput(NativeCallFrame& frame, StrView functionName) : frame_(&frame), functionName_(functionName) {}

    void append(StrView bytes) {
        const usize limit = frame_->stringOutputLimit();
        if (bytes.size() > limit || value_.size() > limit - bytes.size()) {
            throw RuntimeError("string." + Str(functionName_) + ": result exceeds resource limit");
        }
        frame_->consumeNativeWork(bytes.empty() ? 1 : bytes.size());
        value_.append(bytes.data(), bytes.size());
    }

    void append(char byte) {
        append(StrView(&byte, 1));
    }

    void appendRepeated(char byte, usize count) {
        const usize limit = frame_->stringOutputLimit();
        if (count > limit || value_.size() > limit - count) {
            throw RuntimeError("string." + Str(functionName_) + ": result exceeds resource limit");
        }
        frame_->consumeNativeWork(count == 0 ? 1 : count);
        value_.append(count, byte);
    }

    [[nodiscard]] StrView view() const noexcept {
        return value_;
    }

    [[nodiscard]] usize size() const noexcept {
        return value_.size();
    }

private:
    NativeCallFrame* frame_;
    Str functionName_;
    Str value_;
};

[[nodiscard]] LuaInteger stringLengthAsInteger(usize length, StrView name) {
    if (length > static_cast<usize>(std::numeric_limits<LuaInteger>::max())) {
        throw RuntimeError("string." + Str(name) + ": string length is out of integer range");
    }
    return static_cast<LuaInteger>(length);
}

[[nodiscard]] LuaInteger luaPosition(LuaInteger position, usize length) {
    const LuaInteger signedLength = stringLengthAsInteger(length, "position");
    if (position >= 0) {
        return position;
    }
    if (position < -signedLength) {
        return 0;
    }
    return signedLength + position + 1;
}

[[nodiscard]] usize searchStart(LuaInteger position, usize length) {
    if (position > 0) {
        const u64 zeroBased = static_cast<u64>(position - 1);
        return zeroBased > length ? length : static_cast<usize>(zeroBased);
    }
    if (position < 0) {
        const LuaInteger adjusted = luaPosition(position, length);
        return adjusted > 0 ? static_cast<usize>(adjusted - 1) : 0;
    }
    return 0;
}

[[nodiscard]] bool asciiLower(unsigned char byte) noexcept {
    return byte >= 'a' && byte <= 'z';
}

[[nodiscard]] bool asciiUpper(unsigned char byte) noexcept {
    return byte >= 'A' && byte <= 'Z';
}

[[nodiscard]] bool asciiAlpha(unsigned char byte) noexcept {
    return asciiLower(byte) || asciiUpper(byte);
}

[[nodiscard]] bool asciiDigit(unsigned char byte) noexcept {
    return byte >= '0' && byte <= '9';
}

[[nodiscard]] bool asciiAlnum(unsigned char byte) noexcept {
    return asciiAlpha(byte) || asciiDigit(byte);
}

[[nodiscard]] bool asciiSpace(unsigned char byte) noexcept {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r' || byte == '\f' || byte == '\v';
}

[[nodiscard]] bool asciiControl(unsigned char byte) noexcept {
    return byte < 0x20U || byte == 0x7fU;
}

[[nodiscard]] bool asciiHexDigit(unsigned char byte) noexcept {
    return asciiDigit(byte) || (byte >= 'a' && byte <= 'f') || (byte >= 'A' && byte <= 'F');
}

[[nodiscard]] bool asciiPunctuation(unsigned char byte) noexcept {
    return byte >= 0x21U && byte <= 0x7eU && !asciiAlnum(byte);
}

[[nodiscard]] unsigned char asciiToLower(unsigned char byte) noexcept {
    return asciiUpper(byte) ? static_cast<unsigned char>(byte + ('a' - 'A')) : byte;
}

[[nodiscard]] unsigned char asciiToUpper(unsigned char byte) noexcept {
    return asciiLower(byte) ? static_cast<unsigned char>(byte - ('a' - 'A')) : byte;
}

void stringLen(NativeCallFrame& frame) {
    const StrView value = stringArgument(frame.arguments(), 0, "len");
    frame.consumeNativeWork();
    frame.results().addInteger(stringLengthAsInteger(value.size(), "len"));
}

void stringSub(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const StrView value = stringArgument(arguments, 0, "sub");
    const LuaInteger start = integerArgument(arguments, 1, "sub");
    const LuaInteger finish =
        arguments.size() >= 3 ? integerArgument(arguments, 2, "sub") : stringLengthAsInteger(value.size(), "sub");
    LuaInteger first = luaPosition(start, value.size());
    LuaInteger last = luaPosition(finish, value.size());
    first = std::max<LuaInteger>(first, 1);
    last = std::min(last, stringLengthAsInteger(value.size(), "sub"));
    if (first > last) {
        frame.consumeNativeWork();
        frame.results().addString("");
        return;
    }
    const usize offset = static_cast<usize>(first - 1);
    const usize count = static_cast<usize>(last - first + 1);
    frame.consumeNativeWork(count == 0 ? 1 : count);
    frame.results().addString(value.substr(offset, count));
}

template <typename Transform> void transformString(NativeCallFrame& frame, StrView name, Transform transform) {
    const StrView input = stringArgument(frame.arguments(), 0, name);
    StringOutput output(frame, name);
    for (unsigned char byte : input) {
        output.append(static_cast<char>(transform(byte)));
    }
    if (input.empty()) {
        frame.consumeNativeWork();
    }
    frame.results().addString(output.view());
}

void stringUpper(NativeCallFrame& frame) {
    transformString(frame, "upper", asciiToUpper);
}

void stringLower(NativeCallFrame& frame) {
    transformString(frame, "lower", asciiToLower);
}

void stringReverse(NativeCallFrame& frame) {
    const StrView input = stringArgument(frame.arguments(), 0, "reverse");
    StringOutput output(frame, "reverse");
    for (auto it = input.rbegin(); it != input.rend(); ++it) {
        output.append(*it);
    }
    if (input.empty()) {
        frame.consumeNativeWork();
    }
    frame.results().addString(output.view());
}

void stringRep(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const StrView input = stringArgument(arguments, 0, "rep");
    const LuaInteger count = integerArgument(arguments, 1, "rep");
    if (count <= 0 || input.empty()) {
        frame.consumeNativeWork();
        frame.results().addString("");
        return;
    }
    const usize unsignedCount = static_cast<usize>(count);
    const usize limit = frame.stringOutputLimit();
    if (unsignedCount > limit || input.size() > limit / unsignedCount) {
        throw RuntimeError("string.rep: result exceeds resource limit");
    }
    StringOutput output(frame, "rep");
    for (usize index = 0; index < unsignedCount; ++index) {
        output.append(input);
    }
    frame.results().addString(output.view());
}

void stringByte(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const StrView input = stringArgument(arguments, 0, "byte");
    LuaInteger first = luaPosition(arguments.size() >= 2 ? integerArgument(arguments, 1, "byte") : 1, input.size());
    LuaInteger last = arguments.size() >= 3 ? luaPosition(integerArgument(arguments, 2, "byte"), input.size()) : first;
    first = std::max<LuaInteger>(first, 1);
    last = std::min(last, stringLengthAsInteger(input.size(), "byte"));
    if (first > last) {
        frame.consumeNativeWork();
        return;
    }
    const usize count = static_cast<usize>(last - first + 1);
    if (count > frame.resultLimit()) {
        throw RuntimeError("string.byte: return value limit exceeded");
    }
    frame.consumeNativeWork(count);
    for (LuaInteger position = first; position <= last; ++position) {
        frame.results().addInteger(static_cast<unsigned char>(input[static_cast<usize>(position - 1)]));
    }
}

void stringChar(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    StringOutput output(frame, "char");
    for (usize index = 0; index < arguments.size(); ++index) {
        const LuaInteger byte = integerArgument(arguments, index, "char");
        if (byte < 0 || byte > 255) {
            argumentError(index, "string.char", "value out of range");
        }
        output.append(static_cast<char>(byte));
    }
    if (arguments.size() == 0) {
        frame.consumeNativeWork();
    }
    frame.results().addString(output.view());
}

struct MatchCapture {
    const char* begin = nullptr;
    ptrdiff_t length = CaptureUnfinished;
};

struct MatchState {
    NativeCallFrame* frame = nullptr;
    const char* sourceBegin = nullptr;
    const char* sourceEnd = nullptr;
    const char* patternEnd = nullptr;
    usize level = 0;
    usize steps = 0;
    usize stepLimit = 0;
    usize recursion = 0;
    std::array<MatchCapture, MaxCaptures> captures{};
};

class PatternRecursionGuard final {
public:
    explicit PatternRecursionGuard(MatchState& state) : state_(&state) {
        if (state_->recursion >= MaxPatternRecursion) {
            throw RuntimeError("string pattern recursion limit exceeded");
        }
        ++state_->recursion;
    }

    ~PatternRecursionGuard() {
        --state_->recursion;
    }

private:
    MatchState* state_;
};

void patternStep(MatchState& state, usize units = 1) {
    if (units > state.stepLimit || state.steps > state.stepLimit - units) {
        throw RuntimeError("string pattern step limit exceeded");
    }
    state.steps += units;
    state.frame->consumeNativeWork(units);
}

[[nodiscard]] bool matchClass(unsigned char byte, unsigned char patternClass) noexcept {
    const bool invert = asciiUpper(patternClass);
    const unsigned char category = asciiToLower(patternClass);
    bool result = false;
    switch (category) {
    case 'a':
        result = asciiAlpha(byte);
        break;
    case 'c':
        result = asciiControl(byte);
        break;
    case 'd':
        result = asciiDigit(byte);
        break;
    case 'l':
        result = asciiLower(byte);
        break;
    case 'p':
        result = asciiPunctuation(byte);
        break;
    case 's':
        result = asciiSpace(byte);
        break;
    case 'u':
        result = asciiUpper(byte);
        break;
    case 'w':
        result = asciiAlnum(byte);
        break;
    case 'x':
        result = asciiHexDigit(byte);
        break;
    case 'z':
        result = byte == 0;
        break;
    default:
        return byte == patternClass;
    }
    return invert ? !result : result;
}

[[nodiscard]] const char* classEnd(MatchState& state, const char* pattern) {
    if (pattern >= state.patternEnd) {
        throw RuntimeError("malformed string pattern");
    }
    if (*pattern == PatternEscape) {
        if (pattern + 1 >= state.patternEnd) {
            throw RuntimeError("malformed string pattern (ends with '%')");
        }
        return pattern + 2;
    }
    if (*pattern != '[') {
        return pattern + 1;
    }
    const char* cursor = pattern + 1;
    if (cursor < state.patternEnd && *cursor == '^') {
        ++cursor;
    }
    while (cursor < state.patternEnd) {
        if (*cursor == ']') {
            return cursor + 1;
        }
        if (*cursor == PatternEscape) {
            ++cursor;
            if (cursor >= state.patternEnd) {
                break;
            }
        }
        ++cursor;
    }
    throw RuntimeError("malformed string pattern (missing ']')");
}

[[nodiscard]] bool singleMatch(unsigned char byte, const char* pattern, const char* end) noexcept {
    if (*pattern == '.') {
        return true;
    }
    if (*pattern == PatternEscape) {
        return matchClass(byte, static_cast<unsigned char>(pattern[1]));
    }
    if (*pattern != '[') {
        return byte == static_cast<unsigned char>(*pattern);
    }
    const char* cursor = pattern + 1;
    bool positive = true;
    if (cursor < end - 1 && *cursor == '^') {
        positive = false;
        ++cursor;
    }
    while (cursor < end - 1) {
        if (*cursor == PatternEscape && cursor + 1 < end - 1) {
            ++cursor;
            if (matchClass(byte, static_cast<unsigned char>(*cursor))) {
                return positive;
            }
        } else if (cursor + 2 < end - 1 && cursor[1] == '-') {
            const unsigned char first = static_cast<unsigned char>(*cursor);
            const unsigned char last = static_cast<unsigned char>(cursor[2]);
            if (first <= byte && byte <= last) {
                return positive;
            }
            cursor += 2;
        } else if (byte == static_cast<unsigned char>(*cursor)) {
            return positive;
        }
        ++cursor;
    }
    return !positive;
}

[[nodiscard]] const char* matchPattern(MatchState& state, const char* source, const char* pattern);

[[nodiscard]] usize captureIndex(MatchState& state, char digit) {
    const i32 index = static_cast<i32>(digit - '1');
    if (index < 0 || static_cast<usize>(index) >= state.level ||
        state.captures[static_cast<usize>(index)].length == CaptureUnfinished) {
        throw RuntimeError("invalid capture index");
    }
    return static_cast<usize>(index);
}

[[nodiscard]] const char* matchCapture(MatchState& state, const char* source, char digit) {
    const MatchCapture& capture = state.captures[captureIndex(state, digit)];
    if (capture.length < 0) {
        return nullptr;
    }
    const usize length = static_cast<usize>(capture.length);
    if (static_cast<usize>(state.sourceEnd - source) < length ||
        !std::equal(capture.begin, capture.begin + length, source)) {
        return nullptr;
    }
    return source + length;
}

[[nodiscard]] const char* matchBalance(MatchState& state, const char* source, const char* pattern) {
    if (pattern + 1 >= state.patternEnd) {
        throw RuntimeError("malformed string pattern (missing balance delimiters)");
    }
    if (source >= state.sourceEnd || *source != *pattern) {
        return nullptr;
    }
    const char open = pattern[0];
    const char close = pattern[1];
    i32 depth = 1;
    while (++source < state.sourceEnd) {
        patternStep(state);
        if (*source == close) {
            if (--depth == 0) {
                return source + 1;
            }
        } else if (*source == open) {
            ++depth;
        }
    }
    return nullptr;
}

[[nodiscard]] const char* startCapture(MatchState& state, const char* source, const char* pattern, ptrdiff_t kind) {
    if (state.level >= MaxCaptures) {
        throw RuntimeError("too many captures in string pattern");
    }
    const usize level = state.level++;
    state.captures[level] = MatchCapture{source, kind};
    const char* result = matchPattern(state, source, pattern);
    if (result == nullptr) {
        --state.level;
    }
    return result;
}

[[nodiscard]] const char* endCapture(MatchState& state, const char* source, const char* pattern) {
    for (usize level = state.level; level > 0; --level) {
        MatchCapture& capture = state.captures[level - 1];
        if (capture.length == CaptureUnfinished) {
            capture.length = source - capture.begin;
            const char* result = matchPattern(state, source, pattern);
            if (result == nullptr) {
                capture.length = CaptureUnfinished;
            }
            return result;
        }
    }
    throw RuntimeError("invalid pattern capture");
}

[[nodiscard]] const char* maximumExpand(MatchState& state, const char* source, const char* pattern, const char* end) {
    usize count = 0;
    while (source + count < state.sourceEnd && singleMatch(static_cast<unsigned char>(source[count]), pattern, end)) {
        patternStep(state);
        ++count;
    }
    for (;;) {
        patternStep(state);
        if (const char* result = matchPattern(state, source + count, end + 1)) {
            return result;
        }
        if (count == 0) {
            return nullptr;
        }
        --count;
    }
}

[[nodiscard]] const char* minimumExpand(MatchState& state, const char* source, const char* pattern, const char* end) {
    for (;;) {
        patternStep(state);
        if (const char* result = matchPattern(state, source, end + 1)) {
            return result;
        }
        if (source >= state.sourceEnd || !singleMatch(static_cast<unsigned char>(*source), pattern, end)) {
            return nullptr;
        }
        ++source;
    }
}

[[nodiscard]] const char* matchPattern(MatchState& state, const char* source, const char* pattern) {
    PatternRecursionGuard recursion(state);
    for (;;) {
        patternStep(state);
        if (pattern >= state.patternEnd) {
            return source;
        }
        switch (*pattern) {
        case '(':
            return startCapture(
                state, source, pattern + 1 < state.patternEnd && pattern[1] == ')' ? pattern + 2 : pattern + 1,
                pattern + 1 < state.patternEnd && pattern[1] == ')' ? CapturePosition : CaptureUnfinished);
        case ')':
            return endCapture(state, source, pattern + 1);
        case '$':
            if (pattern + 1 >= state.patternEnd) {
                return source == state.sourceEnd ? source : nullptr;
            }
            break;
        case PatternEscape:
            if (pattern + 1 >= state.patternEnd) {
                throw RuntimeError("malformed string pattern (ends with '%')");
            }
            if (pattern[1] == 'b') {
                source = matchBalance(state, source, pattern + 2);
                if (source == nullptr) {
                    return nullptr;
                }
                pattern += 4;
                continue;
            }
            if (pattern[1] == 'f') {
                pattern += 2;
                if (pattern >= state.patternEnd || *pattern != '[') {
                    throw RuntimeError("missing '[' after '%f' in string pattern");
                }
                const char* end = classEnd(state, pattern);
                const unsigned char previous = source == state.sourceBegin ? 0 : static_cast<unsigned char>(source[-1]);
                const unsigned char current = source < state.sourceEnd ? static_cast<unsigned char>(*source) : 0;
                if (singleMatch(previous, pattern, end) || !singleMatch(current, pattern, end)) {
                    return nullptr;
                }
                pattern = end;
                continue;
            }
            if (asciiDigit(static_cast<unsigned char>(pattern[1]))) {
                source = matchCapture(state, source, pattern[1]);
                if (source == nullptr) {
                    return nullptr;
                }
                pattern += 2;
                continue;
            }
            break;
        default:
            break;
        }

        const char* end = classEnd(state, pattern);
        const bool matches = source < state.sourceEnd && singleMatch(static_cast<unsigned char>(*source), pattern, end);
        if (end < state.patternEnd) {
            switch (*end) {
            case '?':
                if (matches) {
                    if (const char* result = matchPattern(state, source + 1, end + 1)) {
                        return result;
                    }
                }
                pattern = end + 1;
                continue;
            case '*':
                return maximumExpand(state, source, pattern, end);
            case '+':
                return matches ? maximumExpand(state, source + 1, pattern, end) : nullptr;
            case '-':
                return minimumExpand(state, source, pattern, end);
            default:
                break;
            }
        }
        if (!matches) {
            return nullptr;
        }
        ++source;
        pattern = end;
    }
}

[[nodiscard]] MatchState makeMatchState(NativeCallFrame& frame, StrView source, StrView pattern) {
    MatchState state;
    state.frame = &frame;
    state.sourceBegin = source.data();
    state.sourceEnd = source.data() + source.size();
    state.patternEnd = pattern.data() + pattern.size();
    state.stepLimit = frame.patternStepLimit();
    return state;
}

[[nodiscard]] Value captureValue(NativeCallFrame& frame, const MatchState& state, usize index, const char* begin,
                                 const char* end) {
    if (index >= state.level) {
        if (index == 0) {
            return frame.internString(StrView(begin, static_cast<usize>(end - begin)));
        }
        throw RuntimeError("invalid capture index");
    }
    const MatchCapture& capture = state.captures[index];
    if (capture.length == CaptureUnfinished) {
        throw RuntimeError("unfinished capture");
    }
    if (capture.length == CapturePosition) {
        return Value(static_cast<LuaInteger>(capture.begin - state.sourceBegin + 1));
    }
    return frame.internString(StrView(capture.begin, static_cast<usize>(capture.length)));
}

[[nodiscard]] usize captureValues(NativeCallFrame& frame, const MatchState& state, const char* begin, const char* end,
                                  std::array<Value, MaxCaptures>& values) {
    const usize count = state.level == 0 ? 1 : state.level;
    if (count > frame.resultLimit()) {
        throw RuntimeError("string pattern produced too many captures");
    }
    for (usize index = 0; index < count; ++index) {
        values[index] = captureValue(frame, state, index, begin, end);
    }
    return count;
}

void publishCaptures(NativeCallFrame& frame, const MatchState& state, const char* begin, const char* end) {
    std::array<Value, MaxCaptures> values{};
    const usize count = captureValues(frame, state, begin, end, values);
    for (usize index = 0; index < count; ++index) {
        frame.results().addValue(values[index]);
    }
}

[[nodiscard]] Opt<usize> plainFind(NativeCallFrame& frame, StrView source, StrView pattern, usize start) {
    if (pattern.empty()) {
        frame.consumeNativeWork();
        return start;
    }
    if (start > source.size() || pattern.size() > source.size() - start) {
        frame.consumeNativeWork();
        return std::nullopt;
    }
    usize steps = 0;
    for (usize position = start; position <= source.size() - pattern.size(); ++position) {
        if (++steps > frame.patternStepLimit()) {
            throw RuntimeError("string.find: pattern step limit exceeded");
        }
        frame.consumeNativeWork(pattern.size());
        if (source.substr(position, pattern.size()) == pattern) {
            return position;
        }
    }
    return std::nullopt;
}

void stringFind(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const StrView source = stringArgument(arguments, 0, "find");
    StrView pattern = stringArgument(arguments, 1, "find");
    const usize start = searchStart(arguments.size() >= 3 ? integerArgument(arguments, 2, "find") : 1, source.size());
    if (arguments.size() >= 4 && truthy(arguments.value(3))) {
        if (const Opt<usize> position = plainFind(frame, source, pattern, start)) {
            frame.results().addInteger(static_cast<LuaInteger>(*position + 1));
            frame.results().addInteger(static_cast<LuaInteger>(*position + pattern.size()));
        } else {
            frame.results().addNil();
        }
        return;
    }
    bool anchored = false;
    if (!pattern.empty() && pattern.front() == '^') {
        anchored = true;
        pattern.remove_prefix(1);
    }
    MatchState state = makeMatchState(frame, source, pattern);
    for (usize position = start; position <= source.size(); ++position) {
        state.level = 0;
        if (const char* end = matchPattern(state, source.data() + position, pattern.data())) {
            const usize resultCount = 2 + state.level;
            if (resultCount > frame.resultLimit()) {
                throw RuntimeError("string.find: return value limit exceeded");
            }
            frame.results().addInteger(static_cast<LuaInteger>(position + 1));
            frame.results().addInteger(static_cast<LuaInteger>(end - source.data()));
            for (usize index = 0; index < state.level; ++index) {
                frame.results().addValue(captureValue(frame, state, index, source.data() + position, end));
            }
            return;
        }
        if (anchored) {
            break;
        }
    }
    frame.results().addNil();
}

void stringMatch(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const StrView source = stringArgument(arguments, 0, "match");
    StrView pattern = stringArgument(arguments, 1, "match");
    const usize start = searchStart(arguments.size() >= 3 ? integerArgument(arguments, 2, "match") : 1, source.size());
    bool anchored = false;
    if (!pattern.empty() && pattern.front() == '^') {
        anchored = true;
        pattern.remove_prefix(1);
    }
    MatchState state = makeMatchState(frame, source, pattern);
    for (usize position = start; position <= source.size(); ++position) {
        state.level = 0;
        if (const char* end = matchPattern(state, source.data() + position, pattern.data())) {
            publishCaptures(frame, state, source.data() + position, end);
            return;
        }
        if (anchored) {
            break;
        }
    }
    frame.results().addNil();
}

void appendStringReplacement(StringOutput& output, const MatchState& state, const char* begin, const char* end,
                             StrView replacement) {
    for (usize index = 0; index < replacement.size(); ++index) {
        if (replacement[index] != PatternEscape) {
            output.append(replacement[index]);
            continue;
        }
        if (++index >= replacement.size()) {
            break;
        }
        const unsigned char escaped = static_cast<unsigned char>(replacement[index]);
        if (!asciiDigit(escaped)) {
            output.append(replacement[index]);
        } else if (escaped == '0') {
            output.append(StrView(begin, static_cast<usize>(end - begin)));
        } else {
            const usize captureIndex = static_cast<usize>(escaped - '1');
            if (captureIndex >= state.level) {
                if (captureIndex == 0) {
                    output.append(StrView(begin, static_cast<usize>(end - begin)));
                    continue;
                }
                throw RuntimeError("invalid capture index");
            }
            const MatchCapture& capture = state.captures[captureIndex];
            if (capture.length == CapturePosition) {
                output.append(integerToStr(capture.begin - state.sourceBegin + 1));
            } else if (capture.length >= 0) {
                output.append(StrView(capture.begin, static_cast<usize>(capture.length)));
            } else {
                throw RuntimeError("unfinished capture");
            }
        }
    }
}

[[nodiscard]] bool appendReplacementValue(StringOutput& output, const Value& value) {
    if (value.isNil() || (value.isBoolean() && !value.asBoolean())) {
        return false;
    }
    if (value.isString() && value.asString() != nullptr) {
        output.append(value.asString()->view());
        return true;
    }
    if (value.isInteger()) {
        output.append(integerToStr(value.asInteger()));
        return true;
    }
    if (value.isNumber()) {
        output.append(luaNumberToString(value.asNumber()));
        return true;
    }
    throw RuntimeError("string.gsub: invalid replacement value");
}

[[nodiscard]] Value functionReplacement(NativeCallFrame& frame, const Value& function, const MatchState& state,
                                        const char* begin, const char* end) {
    std::array<Value, MaxCaptures> values{};
    const usize count = captureValues(frame, state, begin, end, values);
    const NativeProtectedCallResult call =
        frame.protectedCall(function, std::span<const Value>(values.data(), count), nullptr, static_cast<usize>(1));
    if (!call.succeeded()) {
        if (call.values().empty()) {
            throw RuntimeError("string.gsub: replacement function failed without an error object");
        }
        throw RuntimeError(call.values().front());
    }
    return call.values().empty() ? Value() : call.values().front();
}

void stringGsub(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const StrView source = stringArgument(arguments, 0, "gsub");
    StrView pattern = stringArgument(arguments, 1, "gsub");
    requireArguments(arguments, 3, "gsub");
    const Value replacementValue = arguments.value(2);
    enum class ReplacementKind { String, Table, Function };
    ReplacementKind kind = ReplacementKind::String;
    Str replacement;
    if (replacementValue.isTable()) {
        kind = ReplacementKind::Table;
    } else if (replacementValue.isFunction()) {
        kind = ReplacementKind::Function;
    } else {
        replacement = valueString(replacementValue, 2, "gsub");
    }

    usize maximum = source.size() + 1;
    if (arguments.size() >= 4) {
        const LuaInteger requested = integerArgument(arguments, 3, "gsub");
        maximum = requested <= 0 ? 0 : std::min<usize>(static_cast<usize>(requested), source.size() + 1);
    }
    bool anchored = false;
    if (!pattern.empty() && pattern.front() == '^') {
        anchored = true;
        pattern.remove_prefix(1);
    }
    MatchState state = makeMatchState(frame, source, pattern);
    StringOutput output(frame, "gsub");
    usize replacements = 0;
    usize position = 0;
    while (replacements < maximum) {
        state.level = 0;
        const char* begin = source.data() + position;
        const char* end = matchPattern(state, begin, pattern.data());
        if (end != nullptr) {
            ++replacements;
            bool replaced = true;
            if (kind == ReplacementKind::String) {
                appendStringReplacement(output, state, begin, end, replacement);
            } else if (kind == ReplacementKind::Table) {
                const Value key = captureValue(frame, state, 0, begin, end);
                replaced = appendReplacementValue(output, frame.index(replacementValue, key));
            } else {
                replaced =
                    appendReplacementValue(output, functionReplacement(frame, replacementValue, state, begin, end));
            }
            if (!replaced) {
                output.append(StrView(begin, static_cast<usize>(end - begin)));
            }
            if (end == begin) {
                if (position >= source.size()) {
                    break;
                }
                output.append(source[position]);
                ++position;
            } else {
                position = static_cast<usize>(end - source.data());
            }
        } else {
            if (position >= source.size()) {
                break;
            }
            output.append(source[position++]);
            if (anchored) {
                break;
            }
        }
    }
    if (position < source.size()) {
        output.append(source.substr(position));
    }
    frame.results().addString(output.view());
    frame.results().addInteger(static_cast<LuaInteger>(replacements));
}

void stringGmatchIterator(NativeCallFrame& frame) {
    const Value sourceValue = frame.upvalue(0);
    const Value patternValue = frame.upvalue(1);
    const Value positionValue = frame.upvalue(2);
    if (!sourceValue.isString() || !patternValue.isString() || !positionValue.isInteger()) {
        throw RuntimeError("string.gmatch: invalid iterator state");
    }
    const StrView source = sourceValue.asString()->view();
    const StrView pattern = patternValue.asString()->view();
    const LuaInteger storedPosition = positionValue.asInteger();
    if (storedPosition < 0 || static_cast<u64>(storedPosition) > source.size()) {
        return;
    }
    MatchState state = makeMatchState(frame, source, pattern);
    for (usize position = static_cast<usize>(storedPosition); position <= source.size(); ++position) {
        state.level = 0;
        if (const char* end = matchPattern(state, source.data() + position, pattern.data())) {
            publishCaptures(frame, state, source.data() + position, end);
            const usize next = end == source.data() + position ? position + 1 : static_cast<usize>(end - source.data());
            frame.setUpvalue(2, Value(static_cast<LuaInteger>(next)));
            return;
        }
    }
    frame.setUpvalue(2, Value(static_cast<LuaInteger>(source.size() + 1)));
}

void stringGmatch(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const StrView source = stringArgument(arguments, 0, "gmatch");
    StrView pattern = stringArgument(arguments, 1, "gmatch");
    if (!pattern.empty() && pattern.front() == '^') {
        pattern.remove_prefix(1);
    }
    const std::array<Value, 3> upvalues{frame.internString(source), frame.internString(pattern), Value(LuaInteger{0})};
    frame.results().addNativeClosure(stringGmatchIterator, upvalues);
}

struct FormatModifiers {
    bool left = false;
    bool plus = false;
    bool space = false;
    bool alternate = false;
    bool zero = false;
    usize width = 0;
    Opt<usize> precision;
};

[[nodiscard]] usize parseDecimal(StrView format, usize& cursor, usize limit, StrView functionName) {
    usize value = 0;
    while (cursor < format.size() && asciiDigit(static_cast<unsigned char>(format[cursor]))) {
        const usize digit = static_cast<usize>(format[cursor] - '0');
        if (value > (limit - std::min(limit, digit)) / 10) {
            throw RuntimeError("string." + Str(functionName) + ": result exceeds resource limit");
        }
        value = value * 10 + digit;
        if (value > limit) {
            throw RuntimeError("string." + Str(functionName) + ": result exceeds resource limit");
        }
        ++cursor;
    }
    return value;
}

void appendWidth(StringOutput& output, StrView value, const FormatModifiers& modifiers, usize prefixLength = 0,
                 bool numeric = false) {
    const usize padding = modifiers.width > value.size() ? modifiers.width - value.size() : 0;
    if (modifiers.left) {
        output.append(value);
        output.appendRepeated(' ', padding);
        return;
    }
    if (numeric && modifiers.zero && !modifiers.precision && padding > 0 && prefixLength <= value.size()) {
        output.append(value.substr(0, prefixLength));
        output.appendRepeated('0', padding);
        output.append(value.substr(prefixLength));
        return;
    }
    output.appendRepeated(' ', padding);
    output.append(value);
}

[[nodiscard]] Str unsignedDigits(u64 value, unsigned base, bool uppercase) {
    std::array<char, 65> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, static_cast<int>(base));
    if (converted.ec != std::errc{}) {
        throw RuntimeError("string.format: integer formatting failed");
    }
    Str result(buffer.data(), converted.ptr);
    if (uppercase) {
        std::ranges::transform(result, result.begin(),
                               [](unsigned char byte) { return static_cast<char>(asciiToUpper(byte)); });
    }
    return result;
}

void appendIntegerFormat(StringOutput& output, LuaInteger signedValue, char specifier,
                         const FormatModifiers& modifiers) {
    const bool isSigned = specifier == 'd' || specifier == 'i';
    const unsigned base = specifier == 'o' ? 8U : (specifier == 'x' || specifier == 'X' ? 16U : 10U);
    const bool negative = isSigned && signedValue < 0;
    const u64 bits = static_cast<u64>(signedValue);
    const u64 magnitude = negative ? 0U - bits : bits;
    Str digits = unsignedDigits(magnitude, base, specifier == 'X');
    if (modifiers.precision && *modifiers.precision == 0 && magnitude == 0) {
        digits.clear();
    }
    if (modifiers.precision && digits.size() < *modifiers.precision) {
        digits.insert(0, *modifiers.precision - digits.size(), '0');
    }
    Str prefix;
    if (negative) {
        prefix.push_back('-');
    } else if (isSigned && modifiers.plus) {
        prefix.push_back('+');
    } else if (isSigned && modifiers.space) {
        prefix.push_back(' ');
    }
    if (modifiers.alternate && base == 8U && (digits.empty() || digits.front() != '0')) {
        prefix.push_back('0');
    } else if (modifiers.alternate && base == 16U && magnitude != 0) {
        prefix.append(specifier == 'X' ? "0X" : "0x");
    }
    const usize prefixLength = prefix.size();
    prefix.append(digits);
    appendWidth(output, prefix, modifiers, prefixLength, true);
}

[[nodiscard]] Str floatingFormat(LuaNumber value, char specifier, const FormatModifiers& modifiers) {
    Str format = "{:";
    if (modifiers.plus) {
        format.push_back('+');
    } else if (modifiers.space) {
        format.push_back(' ');
    }
    if (modifiers.alternate) {
        format.push_back('#');
    }
    if (modifiers.precision) {
        format.push_back('.');
        format.append(integerToStr(*modifiers.precision));
    }
    format.push_back(specifier);
    format.push_back('}');
    try {
        Str result;
        std::vformat_to(std::back_inserter(result), format, std::make_format_args(value));
        return result;
    } catch (const std::format_error&) {
        throw RuntimeError("string.format: invalid numeric format");
    }
}

void appendQuoted(StringOutput& output, StrView value) {
    output.append('"');
    for (unsigned char byte : value) {
        if (byte == '"' || byte == '\\' || byte == '\n') {
            output.append('\\');
            output.append(static_cast<char>(byte));
        } else if (byte == 0) {
            output.append("\\000");
        } else {
            output.append(static_cast<char>(byte));
        }
    }
    output.append('"');
}

[[nodiscard]] bool supportedSpecifier(char specifier) noexcept {
    constexpr StrView supported = "cdiEeFfGgoqsuxX";
    return supported.find(specifier) != StrView::npos;
}

void stringFormat(NativeCallFrame& frame) {
    const NativeArgumentReader& arguments = frame.arguments();
    const StrView format = stringArgument(arguments, 0, "format");
    StringOutput output(frame, "format");
    usize cursor = 0;
    usize argument = 1;
    while (cursor < format.size()) {
        if (format[cursor] != '%') {
            output.append(format[cursor++]);
            continue;
        }
        ++cursor;
        if (cursor < format.size() && format[cursor] == '%') {
            output.append('%');
            ++cursor;
            continue;
        }
        if (cursor >= format.size()) {
            throw RuntimeError("invalid option '%' to 'format'");
        }
        FormatModifiers modifiers;
        bool scanningFlags = true;
        while (scanningFlags && cursor < format.size()) {
            switch (format[cursor]) {
            case '-':
                modifiers.left = true;
                break;
            case '+':
                modifiers.plus = true;
                break;
            case ' ':
                modifiers.space = true;
                break;
            case '#':
                modifiers.alternate = true;
                break;
            case '0':
                modifiers.zero = true;
                break;
            default:
                scanningFlags = false;
                continue;
            }
            ++cursor;
        }
        modifiers.width = parseDecimal(format, cursor, frame.stringOutputLimit(), "format");
        if (cursor < format.size() && format[cursor] == '.') {
            ++cursor;
            modifiers.precision = parseDecimal(format, cursor, frame.stringOutputLimit(), "format");
        }
        if (cursor >= format.size() || !supportedSpecifier(format[cursor])) {
            const char option = cursor < format.size() ? format[cursor] : '%';
            Str message("invalid option '%");
            message += option;
            message += "' to 'format'";
            throw RuntimeError(message);
        }
        const char specifier = format[cursor++];
        if (argument >= arguments.size()) {
            throw RuntimeError("string.format: not enough arguments");
        }
        const Value& value = arguments.value(argument++);
        if (specifier == 's') {
            Str text = valueString(value, argument - 1, "format");
            if (modifiers.precision && text.size() > *modifiers.precision) {
                text.resize(*modifiers.precision);
            }
            appendWidth(output, text, modifiers);
        } else if (specifier == 'q') {
            appendQuoted(output, valueString(value, argument - 1, "format"));
        } else if (specifier == 'c') {
            const LuaInteger byte = value.tryGetExactInteger().value_or(std::numeric_limits<LuaInteger>::min());
            if (byte < 0 || byte > 255) {
                argumentError(argument - 1, "string.format", "value out of range");
            }
            const char character = static_cast<char>(byte);
            appendWidth(output, StrView(&character, 1), modifiers);
        } else if (specifier == 'd' || specifier == 'i' || specifier == 'u' || specifier == 'o' || specifier == 'x' ||
                   specifier == 'X') {
            const Opt<LuaInteger> integer = value.tryGetExactInteger();
            if (!integer) {
                argumentError(argument - 1, "string.format", "integer expected");
            }
            appendIntegerFormat(output, *integer, specifier, modifiers);
        } else {
            LuaNumber number = 0.0;
            if (value.isNumber()) {
                number = value.asNumber();
            } else if (value.isInteger()) {
                number = VM::numeric::exactNumber(value.asInteger(), "string.format integer to number conversion");
            } else {
                argumentError(argument - 1, "string.format", "number expected");
            }
            const Str rendered = floatingFormat(number, specifier, modifiers);
            const usize prefixLength =
                !rendered.empty() && (rendered.front() == '-' || rendered.front() == '+' || rendered.front() == ' ')
                    ? 1
                    : 0;
            FormatModifiers widthModifiers = modifiers;
            widthModifiers.precision.reset();
            appendWidth(output, rendered, widthModifiers, prefixLength, true);
        }
    }
    if (format.empty()) {
        frame.consumeNativeWork();
    }
    frame.results().addString(output.view());
}

constexpr std::array<std::pair<StrView, NativeFunction>, 13> StringFunctions{{
    {"len", stringLen},
    {"sub", stringSub},
    {"upper", stringUpper},
    {"lower", stringLower},
    {"reverse", stringReverse},
    {"rep", stringRep},
    {"byte", stringByte},
    {"char", stringChar},
    {"find", stringFind},
    {"gsub", stringGsub},
    {"match", stringMatch},
    {"gmatch", stringGmatch},
    {"format", stringFormat},
}};

void registerFunction(LuaState& state, Table* environment, Table& library, StrView name, NativeFunction callback) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Function* function = gc.createRoot<Function>(callback);
    try {
        function->setEnv(environment);
        library.set(Value(global.getStringPool().intern(name)), Value(function));
    } catch (...) {
        gc.removeRoot(function);
        throw;
    }
    gc.removeRoot(function);
}

void populateStringTable(LuaState& state, Table* environment, Table& library) {
    GlobalState& global = state.getGlobalState();
    for (const auto& [name, callback] : StringFunctions) {
        registerFunction(state, environment, library, name, callback);
    }
    const Value gmatch = library.get(Value(global.getStringPool().intern("gmatch")));
    library.set(Value(global.getStringPool().intern("gfind")), gmatch);
}

void ensureStringMethodTable(LuaState& state) {
    GlobalState& global = state.getGlobalState();
    if (global.getMetatable(ValueType::String) != nullptr) {
        return;
    }
    GarbageCollector& gc = global.getGC();
    Table* metatable = gc.createRoot<Table>();
    Table* methods = gc.createRoot<Table>();
    try {
        populateStringTable(state, nullptr, *methods);
        metatable->set(Value(global.getStringPool().intern("__index")), Value(methods));
        metatable->set(Value(global.getStringPool().intern("__metatable")),
                       Value(global.getStringPool().intern("Luax protected string methods")));
        global.setMetatable(ValueType::String, metatable);
    } catch (...) {
        gc.removeRoot(methods);
        gc.removeRoot(metatable);
        throw;
    }
    gc.removeRoot(methods);
    gc.removeRoot(metatable);
}

} // namespace

void installStringLibrary(LuaState& state, Table& environment) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        populateStringTable(state, &environment, *library);
        environment.set(Value(global.getStringPool().intern("string")), Value(library));
        ensureStringMethodTable(state);
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);
}

} // namespace Lua
