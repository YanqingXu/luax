/** @file standard_library.cpp @brief Product standard-library profile installer. */

#include "stdlib/standard_library.hpp"

#include "runtime/language_profile.hpp"
#include "stdlib/base_library.hpp"
#include "stdlib/bit32_library.hpp"
#include "stdlib/integer_library.hpp"
#include "stdlib/math_library.hpp"
#include "stdlib/string_library.hpp"
#include "stdlib/table_library.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

namespace Lua {

void installProductStandardLibraries(LuaState& state, Table& environment) {
    if (state.getGlobalState().getLanguageProfile() == LanguageProfile::YanGameStrictV1) {
        installBaseLibrary(state, environment);
        installIntegerLibrary(state, environment);
        installBit32Library(state, environment);
        installMathLibrary(state, environment);
        installStringLibrary(state, environment);
        installTableLibrary(state, environment);
    }
}

} // namespace Lua
