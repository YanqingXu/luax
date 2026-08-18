#pragma once

/**
 * @file language_profile.hpp
 * @brief Luax 源码与字节码语义配置标识
 */

namespace Lua {

enum class LanguageProfile {
    Lua51CompatV1,
    YanGameStrictV1,
};

} // namespace Lua
