/** @file json_library.cpp @brief Bounded strict JSON with exact Luax numeric identity. */
#include "stdlib/json_library.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/upvalue.hpp"
#include "core/userdata.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_call.hpp"
#include "stdlib/utf8_utils.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <utility>

namespace Lua {
namespace {

constexpr TypeTag JsonNullTypeTag{0x4c584a4eU, 1U}; // "LXJN", a private immutable sentinel.

bool isJsonNull(const Value& value) noexcept {
    return value.isUserdata() && value.asUserdata() != nullptr && value.asUserdata()->getTypeTag() == JsonNullTypeTag &&
           value.asUserdata()->getCapability() == 0;
}

void requireCount(NativeCallFrame& frame, usize minimum, usize maximum, StrView name) {
    const usize count = frame.arguments().size();
    if (count < minimum || count > maximum) {
        throw RuntimeError("json." + Str(name) + ": incorrect argument count");
    }
}

class JsonParser final {
public:
    JsonParser(NativeCallFrame& frame, StrView text, Value nullValue) : frame_(frame), text_(text), null_(nullValue) {
        if (text.size() > frame.jsonInputLimit()) {
            throw RuntimeError("json.decode: input limit exceeded");
        }
    }

    NativeTemporaryValue parse() {
        skipSpace();
        auto value = parseValue(0);
        skipSpace();
        if (position_ != text_.size()) {
            error("trailing input");
        }
        return value;
    }

private:
    [[noreturn]] void error(StrView message) const {
        throw RuntimeError("json.decode: byte " + integerToStr(position_ + 1) + ": " + Str(message));
    }

    char peek() const noexcept {
        return position_ < text_.size() ? text_[position_] : '\0';
    }
    char take() {
        if (position_ == text_.size()) {
            error("unexpected end of input");
        }
        frame_.consumeNativeWork();
        return text_[position_++];
    }
    void expect(char expected) {
        if (peek() != expected) {
            error("unexpected character");
        }
        take();
    }
    void skipSpace() {
        while (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r') {
            take();
        }
    }
    static bool digit(char c) noexcept {
        return c >= '0' && c <= '9';
    }

    u32 hex4() {
        u32 result = 0;
        for (usize i = 0; i != 4; ++i) {
            const char c = take();
            u32 digitValue;
            if (c >= '0' && c <= '9')
                digitValue = static_cast<u32>(c - '0');
            else if (c >= 'a' && c <= 'f')
                digitValue = static_cast<u32>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                digitValue = static_cast<u32>(c - 'A' + 10);
            else
                error("invalid unicode escape");
            result = result * 16U + digitValue;
        }
        return result;
    }

    NativeTemporaryValue parseString() {
        expect('"');
        auto bytes = frame_.makeByteBuffer();
        while (peek() != '"') {
            const char c = take();
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 0x20U)
                error("unescaped control character");
            if (c == '\\') {
                const char escape = take();
                switch (escape) {
                case '"':
                case '\\':
                case '/':
                    bytes.push_back(escape);
                    break;
                case 'b':
                    bytes.push_back('\b');
                    break;
                case 'f':
                    bytes.push_back('\f');
                    break;
                case 'n':
                    bytes.push_back('\n');
                    break;
                case 'r':
                    bytes.push_back('\r');
                    break;
                case 't':
                    bytes.push_back('\t');
                    break;
                case 'u': {
                    u32 codepoint = hex4();
                    if (codepoint >= 0xd800U && codepoint <= 0xdbffU) {
                        expect('\\');
                        expect('u');
                        const u32 low = hex4();
                        if (low < 0xdc00U || low > 0xdfffU)
                            error("unpaired unicode surrogate");
                        codepoint = 0x10000U + (codepoint - 0xd800U) * 0x400U + low - 0xdc00U;
                    }
                    char encoded[4];
                    const usize width = utf8::encode(codepoint, encoded);
                    if (width == 0)
                        error("invalid unicode scalar");
                    bytes.insert(bytes.end(), encoded, encoded + width);
                    break;
                }
                default:
                    error("invalid escape");
                }
            } else if (byte >= 0x80U) {
                utf8::Decoded decoded{};
                if (!utf8::decode(text_, position_ - 1, decoded))
                    error("invalid UTF-8");
                const usize begin = position_ - 1;
                for (usize i = 1; i < decoded.width; ++i)
                    take();
                bytes.insert(bytes.end(), text_.data() + begin, text_.data() + begin + decoded.width);
            } else {
                bytes.push_back(c);
            }
            if (bytes.size() > frame_.stringOutputLimit())
                error("string limit exceeded");
        }
        expect('"');
        const StrView value = bytes.empty() ? StrView{} : StrView(bytes.data(), bytes.size());
        return frame_.rootValue(frame_.internString(value));
    }

    NativeTemporaryValue parseNumber() {
        const usize begin = position_;
        if (peek() == '-')
            take();
        if (peek() == '0') {
            take();
            if (digit(peek()))
                error("leading zero");
        } else {
            if (peek() < '1' || peek() > '9')
                error("number expected");
            while (digit(peek()))
                take();
        }
        bool floating = false;
        if (peek() == '.') {
            floating = true;
            take();
            if (!digit(peek()))
                error("fraction requires digits");
            while (digit(peek()))
                take();
        }
        if (peek() == 'e' || peek() == 'E') {
            floating = true;
            take();
            if (peek() == '+' || peek() == '-')
                take();
            if (!digit(peek()))
                error("exponent requires digits");
            while (digit(peek()))
                take();
        }
        const char* first = text_.data() + begin;
        const char* last = text_.data() + position_;
        if (!floating) {
            LuaInteger value = 0;
            const auto parsed = std::from_chars(first, last, value);
            if (parsed.ec == std::errc::result_out_of_range) {
                throw RuntimeError("json.decode: integer out of int64 range", RuntimeFaultKind::IntegerOverflow);
            }
            if (parsed.ec != std::errc{} || parsed.ptr != last)
                error("invalid integer");
            return frame_.rootValue(Value(value));
        }
        LuaNumber value = 0;
        const auto parsed = std::from_chars(first, last, value, std::chars_format::general);
        if (parsed.ec != std::errc{} || parsed.ptr != last || !std::isfinite(value))
            error("number out of range");
        return frame_.rootValue(Value(value));
    }

    NativeTemporaryValue literal(StrView token, const Value& value) {
        for (char c : token)
            expect(c);
        return frame_.rootValue(value);
    }

    NativeTemporaryValue parseContainer(usize depth, bool array) {
        if (depth >= frame_.jsonDepthLimit())
            error("depth limit exceeded");
        take();
        auto result = frame_.makeTemporaryTable();
        Table& table = *result.value().asTable();
        table.setJsonKind(array ? Table::JsonKind::Array : Table::JsonKind::Object);
        skipSpace();
        const char closing = array ? ']' : '}';
        if (peek() == closing) {
            take();
            return result;
        }
        LuaInteger index = 1;
        for (;;) {
            if (array) {
                auto value = parseValue(depth + 1);
                table.set(Value(index++), value.value());
            } else {
                if (peek() != '"')
                    error("object key must be a string");
                auto key = parseString();
                if (table.has(key.value()))
                    error("duplicate object key");
                skipSpace();
                expect(':');
                skipSpace();
                auto value = parseValue(depth + 1);
                table.set(key.value(), value.value());
            }
            skipSpace();
            if (peek() == closing) {
                take();
                return result;
            }
            expect(',');
            skipSpace();
        }
    }

    NativeTemporaryValue parseValue(usize depth) {
        if (nodes_ >= frame_.jsonNodeLimit())
            error("node limit exceeded");
        ++nodes_;
        frame_.consumeNativeWork();
        switch (peek()) {
        case '"':
            return parseString();
        case '[':
            return parseContainer(depth, true);
        case '{':
            return parseContainer(depth, false);
        case 't':
            return literal("true", Value(true));
        case 'f':
            return literal("false", Value(false));
        case 'n':
            return literal("null", null_);
        default:
            return parseNumber();
        }
    }

    NativeCallFrame& frame_;
    StrView text_;
    Value null_;
    usize position_ = 0;
    usize nodes_ = 0;
};

class JsonEncoder final {
public:
    explicit JsonEncoder(NativeCallFrame& frame)
        : frame_(frame), output_(frame.makeByteBuffer()), active_(frame.makeValueBuffer()) {}

    void encode(const Value& value) {
        writeValue(value, 0);
    }
    StrView output() const noexcept {
        return output_.empty() ? StrView{} : StrView(output_.data(), output_.size());
    }

private:
    void append(StrView text) {
        const usize limit = std::min(frame_.jsonOutputLimit(), frame_.stringOutputLimit());
        if (text.size() > limit || output_.size() > limit - text.size()) {
            throw RuntimeError("json.encode: output limit exceeded");
        }
        frame_.consumeNativeWork(text.empty() ? 1 : text.size());
        output_.insert(output_.end(), text.begin(), text.end());
    }

    void writeString(StrView text) {
        append("\"");
        constexpr char hex[] = "0123456789abcdef";
        for (usize i = 0; i < text.size();) {
            const auto c = static_cast<unsigned char>(text[i]);
            if (c == '"') {
                append("\\\"");
                ++i;
            } else if (c == '\\') {
                append("\\\\");
                ++i;
            } else if (c < 0x20U) {
                const char escape[]{'\\', 'u', '0', '0', hex[c >> 4U], hex[c & 15U]};
                append(StrView(escape, sizeof(escape)));
                ++i;
            } else {
                utf8::Decoded decoded{};
                if (!utf8::decode(text, i, decoded))
                    throw RuntimeError("json.encode: invalid UTF-8");
                append(text.substr(i, decoded.width));
                i += decoded.width;
            }
        }
        append("\"");
    }

    void writeTable(const Value& value, usize depth) {
        if (depth >= frame_.jsonDepthLimit())
            throw RuntimeError("json.encode: depth limit exceeded");
        for (const Value& parent : active_) {
            frame_.consumeNativeWork();
            if (parent.asTable() == value.asTable())
                throw RuntimeError("json.encode: cyclic table");
        }
        active_.push_back(value);
        const Table& table = *value.asTable();
        // Table::next also visits empty/deleted storage; charge it before beginning the scan.
        frame_.consumeNativeWork(table.rawTraversalWork());
        auto keys = frame_.makeValueBuffer();
        Value key;
        Value nextKey;
        Value nextValue;
        bool allStrings = true;
        bool allIndices = true;
        LuaInteger maximum = 0;
        while (table.next(key, nextKey, nextValue)) {
            frame_.consumeNativeWork();
            if (keys.size() >= frame_.jsonNodeLimit())
                throw RuntimeError("json.encode: node limit exceeded");
            key = nextKey;
            keys.push_back(key);
            allStrings = allStrings && key.isString();
            const auto index = key.tryGetExactInteger();
            if (!index || *index < 1)
                allIndices = false;
            else
                maximum = std::max(maximum, *index);
        }
        bool array = table.jsonKind() == Table::JsonKind::Array;
        if (table.jsonKind() == Table::JsonKind::Unmarked) {
            array = !keys.empty() && allIndices;
        }
        if (array) {
            if (!allIndices || static_cast<u64>(maximum) != static_cast<u64>(keys.size())) {
                throw RuntimeError("json.encode: array must have dense positive integer keys");
            }
            append("[");
            for (usize i = 0; i < keys.size(); ++i) {
                if (i != 0)
                    append(",");
                writeValue(table.get(Value(static_cast<LuaInteger>(i + 1))), depth + 1);
            }
            append("]");
        } else {
            if (!allStrings)
                throw RuntimeError("json.encode: object keys must be strings");
            std::sort(keys.begin(), keys.end(), [this](const Value& left, const Value& right) {
                const StrView a = left.asString()->view();
                const StrView b = right.asString()->view();
                const usize count = std::min(a.size(), b.size());
                for (usize i = 0; i < count; ++i) {
                    frame_.consumeNativeWork();
                    const auto x = static_cast<unsigned char>(a[i]);
                    const auto y = static_cast<unsigned char>(b[i]);
                    if (x != y)
                        return x < y;
                }
                frame_.consumeNativeWork();
                return a.size() < b.size();
            });
            append("{");
            for (usize i = 0; i < keys.size(); ++i) {
                if (i != 0)
                    append(",");
                writeString(keys[i].asString()->view());
                append(":");
                writeValue(table.get(keys[i]), depth + 1);
            }
            append("}");
        }
        active_.pop_back();
    }

    void writeValue(const Value& value, usize depth) {
        if (nodes_ >= frame_.jsonNodeLimit())
            throw RuntimeError("json.encode: node limit exceeded");
        ++nodes_;
        frame_.consumeNativeWork();
        if (isJsonNull(value)) {
            append("null");
            return;
        }
        if (value.isBoolean()) {
            append(value.asBoolean() ? "true" : "false");
            return;
        }
        if (value.isString()) {
            writeString(value.asString()->view());
            return;
        }
        if (value.isTable()) {
            writeTable(value, depth);
            return;
        }
        std::array<char, 128> buffer{};
        if (value.isInteger()) {
            const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value.asInteger());
            if (converted.ec != std::errc{})
                throw RuntimeError("json.encode: integer formatting failed");
            append(StrView(buffer.data(), static_cast<usize>(converted.ptr - buffer.data())));
            return;
        }
        if (value.isNumber()) {
            if (!std::isfinite(value.asNumber()))
                throw RuntimeError("json.encode: non-finite number");
            const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value.asNumber(),
                                                 std::chars_format::general);
            if (converted.ec != std::errc{})
                throw RuntimeError("json.encode: number formatting failed");
            const StrView text(buffer.data(), static_cast<usize>(converted.ptr - buffer.data()));
            append(text);
            if (text.find_first_of(".eE") == StrView::npos)
                append(".0");
            return;
        }
        throw RuntimeError("json.encode: unsupported value type; use json.null for null");
    }

    NativeCallFrame& frame_;
    LuaVector<char> output_;
    LuaVector<Value> active_;
    usize nodes_ = 0;
};

void jsonEncode(NativeCallFrame& frame) {
    requireCount(frame, 1, 1, "encode");
    JsonEncoder encoder(frame);
    encoder.encode(frame.arguments().value(0));
    frame.results().addString(encoder.output());
}

void jsonDecode(NativeCallFrame& frame) {
    requireCount(frame, 1, 1, "decode");
    const Value& input = frame.arguments().value(0);
    if (!input.isString())
        throw RuntimeError("json.decode: string expected");
    JsonParser parser(frame, input.asString()->view(), frame.upvalue(0));
    auto value = parser.parse();
    frame.results().addValue(value.value());
}

void jsonContainer(NativeCallFrame& frame, Table::JsonKind kind) {
    requireCount(frame, 0, 1, kind == Table::JsonKind::Array ? "array" : "object");
    auto result = frame.makeTemporaryTable();
    Table& table = *result.value().asTable();
    table.setJsonKind(kind);
    frame.consumeNativeWork();
    if (frame.arguments().size() != 0) {
        const Value& input = frame.arguments().value(0);
        if (!input.isTable())
            throw RuntimeError("json container constructor: table expected");
        frame.consumeNativeWork(input.asTable()->rawTraversalWork());
        Value key;
        Value nextKey;
        Value nextValue;
        usize count = 0;
        LuaInteger maximum = 0;
        while (input.asTable()->next(key, nextKey, nextValue)) {
            frame.consumeNativeWork();
            if (++count >= frame.jsonNodeLimit())
                throw RuntimeError("json container constructor: node limit exceeded");
            key = nextKey;
            if (kind == Table::JsonKind::Object && !key.isString()) {
                throw RuntimeError("json.object: string keys expected");
            }
            if (kind == Table::JsonKind::Array) {
                const auto index = key.tryGetExactInteger();
                if (!index || *index < 1)
                    throw RuntimeError("json.array: positive integer keys expected");
                maximum = std::max(maximum, *index);
            }
            table.set(key, nextValue);
        }
        if (kind == Table::JsonKind::Array && static_cast<u64>(maximum) != static_cast<u64>(count)) {
            throw RuntimeError("json.array: dense array expected");
        }
    }
    frame.results().addValue(result.value());
}

void jsonArray(NativeCallFrame& frame) {
    jsonContainer(frame, Table::JsonKind::Array);
}
void jsonObject(NativeCallFrame& frame) {
    jsonContainer(frame, Table::JsonKind::Object);
}

constexpr std::array<std::pair<StrView, NativeFunction>, 4> JsonFunctions{{
    {"encode", jsonEncode},
    {"decode", jsonDecode},
    {"array", jsonArray},
    {"object", jsonObject},
}};

void registerFunction(LuaState& state, Table& environment, Table& library, StrView name, NativeFunction callback,
                      const Value& nullValue) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Function* function = gc.createRoot<Function>(callback);
    try {
        function->setEnv(&environment);
        Upvalue* upvalue = gc.createRoot<Upvalue>(nullValue);
        try {
            function->addUpvalue(upvalue);
        } catch (...) {
            gc.removeRoot(upvalue);
            throw;
        }
        gc.removeRoot(upvalue);
        library.set(Value(global.getStringPool().intern(name)), Value(function));
    } catch (...) {
        gc.removeRoot(function);
        throw;
    }
    gc.removeRoot(function);
}

} // namespace

void installJsonLibrary(LuaState& state, Table& environment) {
    GlobalState& global = state.getGlobalState();
    GarbageCollector& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        environment.set(Value(global.getStringPool().intern("json")), Value(library));
        Userdata* sentinel = gc.createRoot<Userdata>(0);
        sentinel->tagRawData(JsonNullTypeTag);
        try {
            library->set(Value(global.getStringPool().intern("null")), Value(sentinel));
        } catch (...) {
            gc.removeRoot(sentinel);
            throw;
        }
        gc.removeRoot(sentinel);
        for (const auto& [name, callback] : JsonFunctions) {
            registerFunction(state, environment, *library, name, callback, Value(sentinel));
        }
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);
}

} // namespace Lua
