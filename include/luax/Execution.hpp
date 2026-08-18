#pragma once

#include <luax/Value.hpp>

#include <vector>

namespace luax {

struct CallResult {
    std::vector<OwnedValue> values;
};

} // namespace luax
