#pragma once

/**
 * @file language_profile.hpp
 * @brief Luax 源码与字节码语义配置标识
 */

#include "common/types.hpp"

namespace Lua {

/**
 * @brief 稳定语言语义身份。
 *
 * 高 16 位标识配置族，低 16 位标识语义版本。已发布 wire ID 永不重用。
 * Unspecified 仅供尚未迁移的内部手工 Proto 使用，不允许进入私有 chunk。
 */
enum class LanguageProfile : u32 {
    Unspecified = 0,
    Lua51CompatV1 = 0x0001'0001U,
    YanGameStrictV1 = 0x0002'0001U,
};

[[nodiscard]] constexpr bool isKnownLanguageProfile(LanguageProfile profile) noexcept {
    return profile == LanguageProfile::Lua51CompatV1 || profile == LanguageProfile::YanGameStrictV1;
}

[[nodiscard]] constexpr u32 languageProfileWireId(LanguageProfile profile) noexcept {
    return static_cast<u32>(profile);
}

[[nodiscard]] constexpr LanguageProfile languageProfileFromWireId(u32 id) noexcept {
    const LanguageProfile profile = static_cast<LanguageProfile>(id);
    return isKnownLanguageProfile(profile) ? profile : LanguageProfile::Unspecified;
}

[[nodiscard]] constexpr StrView languageProfileName(LanguageProfile profile) noexcept {
    switch (profile) {
    case LanguageProfile::Lua51CompatV1:
        return "Lua51CompatV1";
    case LanguageProfile::YanGameStrictV1:
        return "YanGameStrictV1";
    case LanguageProfile::Unspecified:
        return "Unspecified";
    }
    return "UnknownLanguageProfile";
}

} // namespace Lua
