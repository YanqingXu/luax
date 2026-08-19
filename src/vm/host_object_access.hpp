#pragma once

namespace Lua {

class LuaState;
class Userdata;
class Value;

/** Runtime-owned router for opaque Host object member access. */
class HostObjectAccess {
public:
    [[nodiscard]] virtual bool get(LuaState& state, Userdata& object, const Value& key,
                                   Value& result) = 0;
    [[nodiscard]] virtual bool set(LuaState& state, Userdata& object, const Value& key,
                                   const Value& value) = 0;

protected:
    HostObjectAccess() = default;
    virtual ~HostObjectAccess() = default;
};

} // namespace Lua
