#pragma once

/**
 * @file native_function.hpp
 * @brief Product-only typed callback identity for VM-owned standard libraries.
 */

namespace Lua {

class NativeCallFrame;

/** A VM-owned native callback that publishes results through its typed frame. */
using NativeFunction = void (*)(NativeCallFrame& frame);

} // namespace Lua
