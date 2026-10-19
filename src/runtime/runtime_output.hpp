#pragma once

/**
 * @file runtime_output.hpp
 * @brief 嵌入式或运行时前端使用的可选宿主输出通道。
 */

#include "common/lua_types.hpp"

namespace luax::core {

class RuntimeOutputSink {
public:
    virtual ~RuntimeOutputSink() = default;
    virtual void writeRuntimeOutput(StrView text, bool standardError) = 0;
};

} // 命名空间 luax::core
