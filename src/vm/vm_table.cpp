/**
 * @file vm_table.cpp
 * @brief 虚拟机表构造辅助函数
 */

#include "vm/vm_internal.hpp"

#include "common/lua_error.hpp"
#include "core/table.hpp"
#include "vm/state/call_info.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm_constants.hpp"
#include <span>

namespace luax::core::VM::detail {

void setList(LuaState* L, Value* base, i32 a, i32 b, i32 c) {
    if (!base[a].isTable()) {
        throw RuntimeError("VM: SETLIST requires table");
    }

    Table* table = base[a].asTable();
    i32 n = b;

    if (n == 0) {
        CallInfo& ci = L->getCurrentCallInfo();
        usize ra = ci.base + static_cast<usize>(a);
        n = static_cast<i32>(L->getAbsoluteTop() - ra) - 1;
        L->setAbsoluteTop(ci.top);
    }

    i32 baseIndex = (c - 1) * FIELDS_PER_FLUSH;
    if (n > 0) {
        table->setArrayRange(baseIndex + 1, luax::Span<const Value>(base + a + 1, static_cast<usize>(n)));
    }
}

} // 命名空间 luax::core::VM::detail
