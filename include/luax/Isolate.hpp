#pragma once

#include <luax/Error.hpp>
#include <luax/Execution.hpp>
#include <luax/Host.hpp>
#include <luax/Module.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace luax {

namespace detail {
struct RuntimeControl;
}

class Runtime;

class Isolate {
public:
    Isolate() noexcept = default;

    [[nodiscard]] Result<ModuleHandle> compile(std::string_view source,
                                               std::string_view chunkName = "=(luax)") const noexcept;
    [[nodiscard]] Result<FunctionHandle> findFunction(ModuleHandle module, std::string_view name) const noexcept;
    [[nodiscard]] Result<FunctionHandle> registerHostFunction(ModuleHandle module, std::string_view name,
                                                              HostFunction function) const noexcept;
    [[nodiscard]] Result<CallResult> call(ModuleHandle module,
                                          std::span<const ValueView> arguments = {}) const noexcept;
    [[nodiscard]] Result<CallResult> call(FunctionHandle function,
                                          std::span<const ValueView> arguments = {}) const noexcept;
    [[nodiscard]] Status unload(ModuleHandle module) const noexcept;
    [[nodiscard]] Status close() const noexcept;

    [[nodiscard]] bool valid() const noexcept {
        return runtimeIdentity_ != 0 && generation_ != 0;
    }

private:
    friend class Runtime;

    Isolate(std::shared_ptr<detail::RuntimeControl> control, std::uint64_t runtimeIdentity, std::uint32_t slot,
            std::uint32_t generation) noexcept
        : control_(std::move(control)), runtimeIdentity_(runtimeIdentity), slot_(slot), generation_(generation) {}

    std::shared_ptr<detail::RuntimeControl> control_;
    std::uint64_t runtimeIdentity_ = 0;
    std::uint32_t slot_ = 0;
    std::uint32_t generation_ = 0;
};

} // namespace luax
