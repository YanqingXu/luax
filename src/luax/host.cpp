#include <luax/Host.hpp>

static_assert(!std::is_copy_constructible_v<luax::HostFunction>);
static_assert(std::is_nothrow_move_constructible_v<luax::HostFunction>);
