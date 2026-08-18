#pragma once

#include <cstdint>

namespace luax {

class Isolate;

class FunctionHandle {
public:
    FunctionHandle() noexcept = default;

    [[nodiscard]] bool valid() const noexcept {
        return runtimeIdentity_ != 0 && isolateGeneration_ != 0 && moduleGeneration_ != 0 && functionGeneration_ != 0;
    }

private:
    friend class Isolate;

    FunctionHandle(std::uint64_t runtimeIdentity, std::uint32_t isolateSlot, std::uint32_t isolateGeneration,
                   std::uint32_t moduleSlot, std::uint32_t moduleGeneration, std::uint32_t functionSlot,
                   std::uint32_t functionGeneration) noexcept
        : runtimeIdentity_(runtimeIdentity), isolateSlot_(isolateSlot), isolateGeneration_(isolateGeneration),
          moduleSlot_(moduleSlot), moduleGeneration_(moduleGeneration), functionSlot_(functionSlot),
          functionGeneration_(functionGeneration) {}

    std::uint64_t runtimeIdentity_ = 0;
    std::uint32_t isolateSlot_ = 0;
    std::uint32_t isolateGeneration_ = 0;
    std::uint32_t moduleSlot_ = 0;
    std::uint32_t moduleGeneration_ = 0;
    std::uint32_t functionSlot_ = 0;
    std::uint32_t functionGeneration_ = 0;
};

class ModuleHandle {
public:
    ModuleHandle() noexcept = default;

    [[nodiscard]] bool valid() const noexcept {
        return runtimeIdentity_ != 0 && isolateGeneration_ != 0 && moduleGeneration_ != 0;
    }

private:
    friend class Isolate;

    ModuleHandle(std::uint64_t runtimeIdentity, std::uint32_t isolateSlot, std::uint32_t isolateGeneration,
                 std::uint32_t moduleSlot, std::uint32_t moduleGeneration) noexcept
        : runtimeIdentity_(runtimeIdentity), isolateSlot_(isolateSlot), isolateGeneration_(isolateGeneration),
          moduleSlot_(moduleSlot), moduleGeneration_(moduleGeneration) {}

    std::uint64_t runtimeIdentity_ = 0;
    std::uint32_t isolateSlot_ = 0;
    std::uint32_t isolateGeneration_ = 0;
    std::uint32_t moduleSlot_ = 0;
    std::uint32_t moduleGeneration_ = 0;
};

} // namespace luax
