#pragma once

#include <luax/Error.hpp>

#include <optional>

namespace luax {
struct RuntimeConfig;
}

namespace luax::detail {

[[nodiscard]] std::optional<Error> validateConfig(const RuntimeConfig& config);

} // namespace luax::detail
