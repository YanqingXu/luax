#pragma once

/**
 * @file native_function.hpp
 * @brief 产品专用类型化回调标识，用于 VM 所有的标准库。
 */

namespace luax::core {

class NativeCallFrame;

/** 由 VM 管理的原生回调，通过其类型化栈帧发布结果。 */
using NativeFunction = void (*)(NativeCallFrame& frame);

} // 命名空间 luax::core
