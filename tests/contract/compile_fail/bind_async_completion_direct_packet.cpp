#include <luax/bind/Bind.hpp>

int main() {
    luax::bind::AsyncCompletionPacket invalid;
    return invalid.succeeded() ? 0 : 1;
}
