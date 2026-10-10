#pragma once

#include <luax/Types.hpp>

namespace luax {

/** Luax has one language. This version identifies its semantics in compiled artifacts. */
inline constexpr u32 currentLanguageVersion = 1;
inline constexpr StrView languageName = "Luax";

} // 命名空间 luax
