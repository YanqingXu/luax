#include <luax/bind/Bind.hpp>

#include <string_view>

int main() {
    const luax::Isolate isolate;
    const luax::FunctionHandle function;
    auto result = luax::bind::callAs<std::string_view>(isolate, function);
    return result ? 0 : 1;
}
