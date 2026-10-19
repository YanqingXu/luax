/**
 * @file value.cpp
 * @brief Value类的实现文件
 */

#include "core/value.hpp"

#include <array>
#include <charconv>
#include <cstdint>

namespace luax::core {
namespace {

template <typename Number>
void appendNumber(OwnedStr& result, Number value, int base = 10) {
    luax::Arr<char, 128> buffer{};
    const auto converted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, base);
    if (converted.ec != std::errc{}) {
        throw std::bad_alloc();
    }
    result.append(buffer.data(), converted.ptr);
}

void appendFixedNumber(OwnedStr& result, LuaNumber value) {
    luax::Arr<char, 128> buffer{};
    const auto converted =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed, 6);
    if (converted.ec != std::errc{}) {
        throw std::bad_alloc();
    }
    result.append(buffer.data(), converted.ptr);
}

void appendPointer(OwnedStr& result, const void* pointer) {
    result += "0x";
    appendNumber(result, reinterpret_cast<std::uintptr_t>(pointer), 16);
}

} // 命名空间

/**
 * @brief 获取值的字符串表示（用于调试）
 *
 * 实现说明：
 * 这个方法主要用于调试和日志输出，提供值的可读表示。
 * 对于GC对象，只显示类型和指针地址，不访问对象内容。
 */
OwnedStr Value::toString() const {
    OwnedStr result;

    switch (getType()) {
    case ValueType::Nil:
        result = "nil";
        break;

    case ValueType::Boolean:
        result = asBoolean() ? "true" : "false";
        break;

    case ValueType::Number:
        appendFixedNumber(result, asNumber());
        break;

    case ValueType::Integer:
        appendNumber(result, asInteger());
        break;

    case ValueType::TaggedScalar: {
        const TaggedScalar value = asTaggedScalar();
        result = "tagged_scalar<";
        appendNumber(result, value.type.id);
        result += '@';
        appendNumber(result, value.type.version);
        result += ">:0x";
        luax::Arr<char, 16> bits{};
        const auto converted = std::to_chars(bits.data(), bits.data() + bits.size(), value.bits, 16);
        if (converted.ec != std::errc{}) {
            throw std::bad_alloc();
        }
        result.append(static_cast<usize>(bits.data() + bits.size() - converted.ptr), '0');
        result.append(bits.data(), converted.ptr);
        break;
    }

    case ValueType::LightUserdata:
        result = "lightuserdata: ";
        appendPointer(result, asLightUserdata());
        break;

    case ValueType::String:
        result = "string: ";
        appendPointer(result, asString());
        break;

    case ValueType::Table:
        result = "table: ";
        appendPointer(result, asTable());
        break;

    case ValueType::Function:
        result = "function: ";
        appendPointer(result, asFunction());
        break;

    case ValueType::Userdata:
        result = "userdata: ";
        appendPointer(result, asUserdata());
        break;

    case ValueType::Thread:
        result = "thread: ";
        appendPointer(result, asThread());
        break;

    default:
        result = "unknown";
        break;
    }

    return result;
}

} // 命名空间 luax::core
