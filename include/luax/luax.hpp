#pragma once

#ifndef __cplusplus
#error "LUAX_REQUIRES_CPP: Luax public headers require a C++ compiler."
#else

#include <luax/Async.hpp>
#include <luax/ByteIo.hpp>
#include <luax/Bundle.hpp>
#include <luax/Debugger.hpp>
#include <luax/Error.hpp>
#include <luax/Execution.hpp>
#include <luax/Host.hpp>
#include <luax/Isolate.hpp>
#include <luax/Language.hpp>
#include <luax/Memory.hpp>
#include <luax/Metrics.hpp>
#include <luax/Module.hpp>
#include <luax/MoveOnlyFunction.hpp>
#include <luax/Runtime.hpp>
#include <luax/Types.hpp>
#include <luax/Value.hpp>
#include <luax/Version.hpp>

#endif // __cplusplus
