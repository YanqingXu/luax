#pragma once

#include <luax/Error.hpp>

#include "common/lua_error.hpp"

#include <utility>

namespace luax::core {

class HostCallError final : public RuntimeError {
public:
    explicit HostCallError(luax::Error error) : RuntimeError(OwnedStr(error.message())), error_(std::move(error)) {}

    [[nodiscard]] luax::Error takeError() noexcept {
        return std::move(error_);
    }

private:
    luax::Error error_;
};

} // 命名空间 luax::core
