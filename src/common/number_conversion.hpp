#pragma once

/**
 * @file number_conversion.hpp
 * @brief Lua 数值解析、格式化与安全转换辅助函数
 */

#include "common/lua_types.hpp"
#include "runtime/lua_allocator.hpp"

#include <array>
#include <cerrno>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <cmath>
#include <expected>
#include <limits>
#include <system_error>

namespace luax::core {

/**
 * @brief Lua 整数转换模式。
 */
enum class IntegerConversion : u8 {
    Truncate,
    Exact,
};

/**
 * @brief Lua 整数转换错误。
 */
enum class IntegerConversionError : u8 {
    NotFinite,
    NotIntegral,
    OutOfRange,
};

/**
 * @brief 将 Lua 数值安全转换为有符号 64 位整数。
 *
 * 上界使用开区间 2^63，避免把无法由 binary64
 * 区分的 INT64_MAX/2^63
 * 边界先转换成有符号整数而触发未定义行为。
 */
[[nodiscard]] inline luax::Expect<LuaInteger, IntegerConversionError>
checkedLuaInteger64(LuaNumber value, IntegerConversion mode = IntegerConversion::Truncate) noexcept {
    if (!std::isfinite(value)) {
        return std::unexpected(IntegerConversionError::NotFinite);
    }

    const LuaNumber truncated = std::trunc(value);
    if (mode == IntegerConversion::Exact && truncated != value) {
        return std::unexpected(IntegerConversionError::NotIntegral);
    }

    constexpr LuaNumber lowerBound = -9223372036854775808.0;
    constexpr LuaNumber upperBound = 9223372036854775808.0;
    if (truncated < lowerBound || truncated >= upperBound) {
        return std::unexpected(IntegerConversionError::OutOfRange);
    }

    return static_cast<LuaInteger>(truncated);
}

/**
 * @brief 按指定进制解析完整的、有符号 64 位整数字符串。
 *
 *
 * 接受首尾空白以及单个正负号；不接受前缀、分隔符、小数或尾随字符。
 * base 为 0 时自动识别十进制或 0x/0X
 * 十六进制；显式 2..36 进制不接受前缀。
 * 溢出返回 nullopt，不经过 binary64。
 */
[[nodiscard]] inline Opt<LuaInteger> parseLuaInteger(StrView text, i32 base = 10) noexcept {
    if (base != 0 && (base < 2 || base > 36)) {
        return std::nullopt;
    }

    usize begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    usize end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    if (begin == end) {
        return std::nullopt;
    }

    bool negative = false;
    if (text[begin] == '-' || text[begin] == '+') {
        negative = text[begin] == '-';
        ++begin;
    }
    if (begin == end) {
        return std::nullopt;
    }

    if (base == 0) {
        if (end - begin >= 2 && text[begin] == '0' && (text[begin + 1] == 'x' || text[begin + 1] == 'X')) {
            base = 16;
            begin += 2;
        } else {
            base = 10;
        }
    }
    if (begin == end) {
        return std::nullopt;
    }

    constexpr u64 minimumMagnitude = u64{1} << 63U;
    constexpr u64 maximumMagnitude = minimumMagnitude - 1U;
    const u64 limit = negative ? minimumMagnitude : maximumMagnitude;
    u64 magnitude = 0;
    for (usize index = begin; index < end; ++index) {
        const unsigned char ch = static_cast<unsigned char>(text[index]);
        i32 digit = -1;
        if (ch >= '0' && ch <= '9') {
            digit = static_cast<i32>(ch - '0');
        } else if (ch >= 'a' && ch <= 'z') {
            digit = static_cast<i32>(ch - 'a') + 10;
        } else if (ch >= 'A' && ch <= 'Z') {
            digit = static_cast<i32>(ch - 'A') + 10;
        }
        if (digit < 0 || digit >= base) {
            return std::nullopt;
        }

        const u64 unsignedDigit = static_cast<u64>(digit);
        const u64 unsignedBase = static_cast<u64>(base);
        if (magnitude > (limit - unsignedDigit) / unsignedBase) {
            return std::nullopt;
        }
        magnitude = magnitude * unsignedBase + unsignedDigit;
    }

    if (!negative) {
        return static_cast<LuaInteger>(magnitude);
    }
    if (magnitude == minimumMagnitude) {
        return std::numeric_limits<LuaInteger>::min();
    }
    return -static_cast<LuaInteger>(magnitude);
}

/**
 * @brief 将 Lua 数值安全转换为 32 位整数。
 * @param value 待转换的数值。
 * @param mode 转换模式。
 * @return 转换后的整数；失败时返回具体错误。
 */
[[nodiscard]] inline luax::Expect<i32, IntegerConversionError>
checkedLuaInteger(LuaNumber value, IntegerConversion mode = IntegerConversion::Truncate) noexcept {
    if (!std::isfinite(value)) {
        return std::unexpected(IntegerConversionError::NotFinite);
    }

    const LuaNumber truncated = std::trunc(value);
    if (mode == IntegerConversion::Exact && truncated != value) {
        return std::unexpected(IntegerConversionError::NotIntegral);
    }

    if (truncated < static_cast<LuaNumber>(std::numeric_limits<i32>::min()) ||
        truncated > static_cast<LuaNumber>(std::numeric_limits<i32>::max())) {
        return std::unexpected(IntegerConversionError::OutOfRange);
    }

    return static_cast<i32>(truncated);
}

/**
 * @brief 按 Lua 数字语法解析字符串。
 * @param text 待解析的文本。
 * @param out 用于接收解析结果。
 * @param allocator 可选的内存分配器。
 * @return 解析成功时返回 true，否则返回 false。
 */
inline bool luaStringToNumber(StrView text, LuaNumber& out, LuaAllocator* allocator = nullptr) {
    LuaString copy(text.begin(), text.end(), LuaStdAllocator<char>(allocator));
    luax::CharPtr start = copy.c_str();
    char* end = nullptr;

    errno = 0;
    LuaNumber value = std::strtod(start, &end);
    if (end == start) {
        return false;
    }

    while (end != nullptr && *end != '\0' && std::isspace(static_cast<unsigned char>(*end)) != 0) {
        ++end;
    }

    if (end == nullptr || *end != '\0' || errno == ERANGE) {
        return false;
    }

    out = value;
    return true;
}

/**
 * @brief 将 Lua 数值格式化到调用方提供的缓冲区中。
 * @param value 待格式化的数值。
 * @param buffer 输出缓冲区。
 * @return 指向格式化结果的字符串视图。
 */
inline StrView luaNumberToView(LuaNumber value, luax::Arr<char, 64>& buffer) {
    const auto result =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::general, 14);

    if (result.ec != std::errc{}) {
        throw std::runtime_error("failed to format Lua number");
    }

    return StrView(buffer.data(), static_cast<usize>(result.ptr - buffer.data()));
}

/**
 * @brief 将 Lua 数值转换为字符串。
 * @param value 待转换的数值。
 * @return 格式化后的字符串。
 */
inline OwnedStr luaNumberToString(LuaNumber value) {
    luax::Arr<char, 64> buffer{};
    return OwnedStr(luaNumberToView(value, buffer));
}

} // 命名空间 luax::core
