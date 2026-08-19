#include <luax/bind/Bind.hpp>

#include <memory>

int main() {
    luax::bind::EncodeContext context(1, 0, 64);
    luax::bind::ReturnSink sink;
    auto pointer = std::make_shared<int>(42);
    auto status = luax::bind::encodeValue(sink, pointer, context);
    return status.has_value() ? 0 : 1;
}
