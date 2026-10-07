#pragma once
#include <luax/StandardServices.hpp>
namespace luax {
/** 仅限 DevelopmentRuntime：系统 UTC 时钟及有界异步 stderr 输出端。 */
[[nodiscard]] StandardServices makeDevelopmentStandardServices();
} // 命名空间 luax
