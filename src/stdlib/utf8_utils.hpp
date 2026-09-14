#pragma once

/** @file utf8_utils.hpp @brief Allocation-free, strict Unicode scalar UTF-8 primitives. */

#include "common/types.hpp"

namespace Lua::utf8 {

struct Decoded {
    u32 codepoint = 0;
    usize width = 0;
};

[[nodiscard]] inline bool isScalar(u32 value) noexcept {
    return value <= 0x10ffffU && !(value >= 0xd800U && value <= 0xdfffU);
}

/** Decode at a zero-based byte offset; reject overlongs, surrogates and truncated sequences. */
[[nodiscard]] inline bool decode(StrView text, usize offset, Decoded& result) noexcept {
    result = {};
    if (offset >= text.size())
        return false;
    const auto lead = static_cast<u8>(text[offset]);
    if (lead < 0x80U) {
        result = {lead, 1};
        return true;
    }
    usize width = 0;
    u32 value = 0;
    u32 minimum = 0;
    if (lead >= 0xc2U && lead <= 0xdfU) {
        width = 2;
        value = lead & 0x1fU;
        minimum = 0x80U;
    } else if (lead >= 0xe0U && lead <= 0xefU) {
        width = 3;
        value = lead & 0x0fU;
        minimum = 0x800U;
    } else if (lead >= 0xf0U && lead <= 0xf4U) {
        width = 4;
        value = lead & 0x07U;
        minimum = 0x10000U;
    } else {
        return false;
    }
    if (width > text.size() - offset)
        return false;
    for (usize index = 1; index < width; ++index) {
        const auto byte = static_cast<u8>(text[offset + index]);
        if ((byte & 0xc0U) != 0x80U)
            return false;
        value = (value << 6U) | (byte & 0x3fU);
    }
    if (value < minimum || !isScalar(value))
        return false;
    result = {value, width};
    return true;
}

/** Write a scalar to output (at least four bytes); return zero for an invalid scalar. */
[[nodiscard]] inline usize encode(u32 value, char* output) noexcept {
    if (!isScalar(value))
        return 0;
    if (value < 0x80U) {
        output[0] = static_cast<char>(value);
        return 1;
    }
    if (value < 0x800U) {
        output[0] = static_cast<char>(0xc0U | (value >> 6U));
        output[1] = static_cast<char>(0x80U | (value & 0x3fU));
        return 2;
    }
    if (value < 0x10000U) {
        output[0] = static_cast<char>(0xe0U | (value >> 12U));
        output[1] = static_cast<char>(0x80U | ((value >> 6U) & 0x3fU));
        output[2] = static_cast<char>(0x80U | (value & 0x3fU));
        return 3;
    }
    output[0] = static_cast<char>(0xf0U | (value >> 18U));
    output[1] = static_cast<char>(0x80U | ((value >> 12U) & 0x3fU));
    output[2] = static_cast<char>(0x80U | ((value >> 6U) & 0x3fU));
    output[3] = static_cast<char>(0x80U | (value & 0x3fU));
    return 4;
}

} // namespace Lua::utf8
