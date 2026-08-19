#include <luax/bind/FunctionTraits.hpp>

struct OverloadedCallable {
    int operator()(int) const;
    double operator()(double) const;
};

int main() {
    using Inferred = luax::bind::FunctionTraits<OverloadedCallable>;
    return sizeof(typename Inferred::return_type) == 0U ? 1 : 0;
}
