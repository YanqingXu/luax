/**
 * @file vm_dispatch_strategy.cpp
 * @brief 默认 VM 调度策略选择
 */

#include "vm/vm_dispatch_strategy.hpp"

namespace luax::core::VM {

luax::CharPtr SwitchDispatch::name() const noexcept {
    return "switch";
}

luax::CharPtr TableDispatch::name() const noexcept {
    return "table";
}

DispatchStrategy& defaultDispatchStrategy() noexcept {
    static SwitchDispatch strategy;
    return strategy;
}

DispatchStrategy& tableDispatchStrategy() noexcept {
    static TableDispatch strategy;
    return strategy;
}

} // 命名空间 luax::core::VM
