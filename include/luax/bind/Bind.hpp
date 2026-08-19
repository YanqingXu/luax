#pragma once

#include <luax/bind/AsyncCompletion.hpp>
#include <luax/bind/AsyncReturn.hpp>
#include <luax/bind/Class.hpp>
#include <luax/bind/Function.hpp>
#include <luax/bind/FunctionTraits.hpp>
#include <luax/bind/Overload.hpp>
#include <luax/bind/ReturnCodec.hpp>
#include <luax/bind/ValueCodec.hpp>

#include <luax/Host.hpp>

namespace luax::bind {

/** @brief Version of the optional header-only Bind component boundary. */
inline constexpr unsigned interfaceVersion = 1U;

} // namespace luax::bind
