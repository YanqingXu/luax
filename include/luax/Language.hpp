#pragma once

#include <cstdint>
#include <string_view>

namespace luax {

/**
 * @brief 编译与执行源码时使用的稳定、可序列化语言语义配置。
 *
 * 高 16 位是配置族，低 16 位是该族的语义版本。数值会进入 bytecode/Bundle
 * 兼容性元数据；已发布值不得重用或改变含义。
 */
enum class LanguageProfile : std::uint32_t {
    lua51_compat_v1 = 0x0001'0001U,
    yan_game_strict_v1 = 0x0002'0001U,
};

[[nodiscard]] constexpr std::uint32_t languageProfileId(LanguageProfile profile) noexcept {
    return static_cast<std::uint32_t>(profile);
}

[[nodiscard]] constexpr std::string_view languageProfileName(LanguageProfile profile) noexcept {
    switch (profile) {
    case LanguageProfile::lua51_compat_v1:
        return "Lua51CompatV1";
    case LanguageProfile::yan_game_strict_v1:
        return "YanGameStrictV1";
    }
    return "UnknownLanguageProfile";
}

} // namespace luax
