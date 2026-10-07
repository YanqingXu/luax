#pragma once

#include <luax/Error.hpp>

#include <optional>

namespace luax {
struct RuntimeConfig;
}

namespace luax::detail {

[[nodiscard]] std::optional<Error> validateConfig(const RuntimeConfig& config);

} // 命名空间 luax::detail
