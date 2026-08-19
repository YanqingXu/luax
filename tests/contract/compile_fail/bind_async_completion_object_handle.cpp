#include <luax/bind/Bind.hpp>

struct Player {};

template <> struct luax::bind::ObjectHandleTraits<Player> {
    static constexpr luax::TypeTag type{0x504c'4159U, 1};
};

int main() {
    using Handle = luax::bind::ActorObjectHandle<Player>;
    auto invalid = luax::bind::function([]() -> luax::bind::AsyncReturn<Handle> {
        return luax::bind::AsyncReturn<Handle>(luax::AwaitRequest{luax::TimerAwait{1}});
    });
    return static_cast<bool>(invalid) ? 0 : 1;
}
