#include <luax/bind/FunctionTraits.hpp>

int main() {
    const auto generic = []<typename Value>(Value value) -> Value { return value; };
    using Inferred = luax::bind::FunctionTraits<decltype(generic)>;
    return sizeof(typename Inferred::return_type) == 0U ? 1 : 0;
}
