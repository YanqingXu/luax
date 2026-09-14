#pragma once
#include <luax/StandardServices.hpp>
namespace luax {
/** DevelopmentRuntime only: system UTC clock and a bounded, asynchronous stderr sink. */
[[nodiscard]] StandardServices makeDevelopmentStandardServices();
} // namespace luax
