/**
 * @file value_serializer.cpp
 * @brief Value → JSON 字符串序列化实现
 */

#include "debug/value_serializer.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/function.hpp"
#include "core/userdata.hpp"

#include <array>
#include <charconv>
#include <cmath>

namespace luax::core {
namespace Trace {

// =========================================================================
// 内部工具
// =========================================================================

namespace {

template <std::integral Integer>
void appendInteger(OwnedStr& output, Integer value, int base = 10, usize minimumWidth = 0) {
    luax::Arr<char, 32> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, base);
    if (converted.ec != std::errc{}) {
        throw std::bad_alloc();
    }
    const usize width = static_cast<usize>(converted.ptr - buffer.data());
    if (width < minimumWidth) {
        output.append(minimumWidth - width, '0');
    }
    output.append(buffer.data(), converted.ptr);
}

OwnedStr formatNumber(f64 value, std::chars_format format, int precision) {
    luax::Arr<char, 128> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, format, precision);
    if (converted.ec != std::errc{}) {
        throw std::bad_alloc();
    }
    return OwnedStr(buffer.data(), converted.ptr);
}

/**
 * @brief 将指针格式化为十六进制 ID 字符串
 */
OwnedStr ptrToHex(const void* p) {
    OwnedStr result = "0x";
    appendInteger(result, reinterpret_cast<uintptr_t>(p), 16);
    return result;
}

} // 命名空间

// =========================================================================
// 公开接口实现
// =========================================================================

luax::CharPtr getValueTypeName(ValueType type) {
    switch (type) {
    case ValueType::Nil:
        return "nil";
    case ValueType::Boolean:
        return "boolean";
    case ValueType::LightUserdata:
        return "lightuserdata";
    case ValueType::Number:
        return "number";
    case ValueType::Integer:
        return "integer";
    case ValueType::TaggedScalar:
        return "tagged_scalar";
    case ValueType::String:
        return "string";
    case ValueType::Table:
        return "table";
    case ValueType::Function:
        return "function";
    case ValueType::Userdata:
        return "userdata";
    case ValueType::Thread:
        return "thread";
    default:
        return "unknown";
    }
}

OwnedStr jsonEscape(StrView s) {
    OwnedStr out;
    out.reserve(s.size() + 8);
    for (char ch : s) {
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(ch) < 0x20) {
                out += "\\u";
                appendInteger(out, static_cast<unsigned>(static_cast<unsigned char>(ch)), 16, 4);
            } else {
                out += ch;
            }
            break;
        }
    }
    return out;
}

OwnedStr serializeValue(const Value& v) {
    switch (v.getType()) {
    case ValueType::Nil:
        return "null";

    case ValueType::Boolean:
        return v.asBoolean() ? "true" : "false";

    case ValueType::Number: {
        f64 n = v.asNumber();
        if (std::isnan(n))
            return "\"NaN\"";
        if (std::isinf(n))
            return n > 0 ? "\"Infinity\"" : "\"-Infinity\"";
        // 整数优化：如果是整数值，不带小数点
        if (n == std::floor(n) && std::abs(n) < 1e15) {
            return formatNumber(n, std::chars_format::fixed, 0);
        }
        return formatNumber(n, std::chars_format::general, 14);
    }

    case ValueType::Integer:
        return integerToStr(v.asInteger());

    case ValueType::TaggedScalar: {
        const TaggedScalar value = v.asTaggedScalar();
        OwnedStr result = "{\"type_tag\":{\"id\":";
        appendInteger(result, value.type.id);
        result += ",\"version\":";
        appendInteger(result, value.type.version);
        result += "},\"bits\":\"0x";
        appendInteger(result, value.bits, 16, 16);
        result += "\"}";
        return result;
    }

    case ValueType::String: {
        GCString* s = v.asString();
        if (!s)
            return "\"\"";
        return "\"" + jsonEscape(s->c_str()) + "\"";
    }

    case ValueType::Table:
        return "\"table:" + ptrToHex(v.asTable()) + "\"";

    case ValueType::Function:
        return "\"function:" + ptrToHex(v.asFunction()) + "\"";

    case ValueType::Userdata:
        return "\"userdata:" + ptrToHex(v.asUserdata()) + "\"";

    case ValueType::Thread:
        return "\"thread:" + ptrToHex(v.asThread()) + "\"";

    case ValueType::LightUserdata:
        return "\"lightuserdata:" + ptrToHex(v.asLightUserdata()) + "\"";

    default:
        return "null";
    }
}

OwnedStr serializeRegisters(const Value* base, i32 maxStack, Proto* proto, i32 pc) {
    OwnedStr out = "[";

    for (i32 i = 0; i < maxStack; ++i) {
        if (i > 0)
            out += ",";

        // 获取局部变量名
        luax::CharPtr name = nullptr;
        if (proto) {
            name = proto->getLocalName(i + 1, pc); // localNumber 从 1 开始
        }

        const Value& val = base[i];

        out += "{\"slot\":";
        out += integerToStr(i);
        out += ",\"name\":";
        if (name) {
            out += "\"" + jsonEscape(name) + "\"";
        } else {
            out += "null";
        }
        out += ",\"value\":";
        out += serializeValue(val);
        out += ",\"type\":\"";
        out += getValueTypeName(val.getType());
        out += "\"}";
    }

    out += "]";
    return out;
}

} // 命名空间 Trace
} // 命名空间 luax::core
