#pragma once

#include "common/types.hpp"
#include "core/value.hpp"
#include <luax/StandardServices.hpp>
#include <span>

namespace Lua {
class Table;
/** Borrowed only during an owner execution segment; VM data never escapes this interface. */
class StandardServiceAccess {
public:
    virtual ~StandardServiceAccess() = default;
    [[nodiscard]] virtual LuaInteger nowMilliseconds(const Table* environment) = 0;
    virtual void emitLog(const Table* environment, luax::LogLevel level, StrView event,
                         std::span<const Value> fields) = 0;
};
} // namespace Lua
