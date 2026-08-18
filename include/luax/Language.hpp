#pragma once

namespace luax {

/** @brief 编译与执行源码时使用的稳定语言语义配置。 */
enum class LanguageProfile {
    lua51_compat_v1,
    yan_game_strict_v1,
};

} // namespace luax
