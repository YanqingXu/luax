#pragma once

#include <luax/Language.hpp>
#include "common/types.hpp"

namespace luax::core {

using luax::currentLanguageVersion;

[[nodiscard]] constexpr bool isSupportedLanguageVersion(u32 version) noexcept {
    return version == currentLanguageVersion;
}

} // namespace luax::core
