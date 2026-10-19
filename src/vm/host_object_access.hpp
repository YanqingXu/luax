#pragma once

namespace luax::core {

class LuaState;
class Userdata;
class Value;

/** 由 Runtime 管理的不透明 Host 对象成员访问路由器。 */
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

} // 命名空间 luax::core
