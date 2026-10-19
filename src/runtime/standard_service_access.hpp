#pragma once

#include "common/lua_types.hpp"
#include "core/value.hpp"
#include <luax/StandardServices.hpp>
#include <span>

namespace luax::core {
class Table;
/** 仅在所有者执行片段期间借用；VM 数据绝不逸出此接口。 */
class StandardServiceAccess {
public:
    virtual ~StandardServiceAccess() = default;
    [[nodiscard]] virtual LuaInteger nowMilliseconds(const Table* environment) = 0;
    virtual void emitLog(const Table* environment, luax::LogLevel level, StrView event,
                         luax::Span<const Value> fields) = 0;
};
} // 命名空间 luax::core
