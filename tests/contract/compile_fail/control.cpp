#include <luax/luax.hpp>
#include <luax/bind/Bind.hpp>

#include <cstdint>

// This target compiles and archives an allowed SDK use. Unresolved runtime
// symbols do not turn successful template compilation into a negative result.
int luaxPublicSdkCompileControl() {
    auto function = luax::bind::function([](std::int64_t value) { return value; });
    return static_cast<int>(sizeof(function) + sizeof(luax::ModuleHandle));
}
