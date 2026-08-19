#pragma once

#include <luax/Host.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>

namespace luax::detail {

struct HostFunctionLimits {
    std::size_t maxArguments = 0;
    std::size_t maxArgumentStringBytes = 0;
    std::size_t maxArgumentBufferBytes = 0;
    std::size_t maxResults = 0;
    std::size_t maxResultStringBytes = 0;
    std::size_t maxResultBufferBytes = 0;
    std::size_t maxDiagnosticBytes = 0;
};

class HostFunctionAccess {
public:
    using ActivityHook = HostFunction::ActivityHook;
    using TaggedScalarValidator = HostFunction::TaggedScalarValidator;

    static void bind(HostFunction& function, std::string name, HostFunctionLimits limits, ActivityHook activityHook,
                     TaggedScalarValidator taggedScalarValidator) {
        function.descriptor_.name = std::move(name);
        function.limits_ = HostFunction::Limits{
            limits.maxArguments,       limits.maxArgumentStringBytes, limits.maxArgumentBufferBytes,
            limits.maxResults,         limits.maxResultStringBytes,   limits.maxResultBufferBytes,
            limits.maxDiagnosticBytes,
        };
        function.activityHook_ = std::move(activityHook);
        function.taggedScalarValidator_ = std::move(taggedScalarValidator);
    }

    [[nodiscard]] static HostFunctionLimits limits(const HostFunction& function) noexcept {
        return {
            function.limits_.maxArguments,           function.limits_.maxArgumentStringBytes,
            function.limits_.maxArgumentBufferBytes, function.limits_.maxResults,
            function.limits_.maxResultStringBytes,   function.limits_.maxResultBufferBytes,
            function.limits_.maxDiagnosticBytes,
        };
    }

    [[nodiscard]] static std::string_view name(const HostFunction& function) noexcept {
        return function.descriptor_.name;
    }

    [[nodiscard]] static const HostFunctionDescriptor& descriptor(const HostFunction& function) noexcept {
        return function.descriptor_;
    }

    [[nodiscard]] static std::uint64_t descriptorStorageBytes(const HostFunction& function,
                                                              std::string_view boundName) noexcept {
        constexpr std::uint64_t fixedBytes = sizeof(std::uint64_t) * 3;
        constexpr std::uint64_t signatureBytes = sizeof(std::uint64_t) * 2;
        constexpr std::uint64_t shapeBytes = 10;
        const auto addSaturated = [](std::uint64_t left, std::uint64_t right) noexcept {
            return right > std::numeric_limits<std::uint64_t>::max() - left
                       ? std::numeric_limits<std::uint64_t>::max()
                       : left + right;
        };
        const auto multiplySaturated = [](std::uint64_t left, std::uint64_t right) noexcept {
            return left != 0 && right > std::numeric_limits<std::uint64_t>::max() / left
                       ? std::numeric_limits<std::uint64_t>::max()
                       : left * right;
        };

        std::uint64_t bytes = addSaturated(fixedBytes, static_cast<std::uint64_t>(boundName.size()));
        bytes = addSaturated(
            bytes, multiplySaturated(static_cast<std::uint64_t>(function.descriptor_.signatures.size()),
                                     signatureBytes));
        for (const HostFunctionSignature& signature : function.descriptor_.signatures) {
            bytes = addSaturated(
                bytes, multiplySaturated(static_cast<std::uint64_t>(signature.arguments.size()), shapeBytes));
            bytes = addSaturated(
                bytes, multiplySaturated(static_cast<std::uint64_t>(signature.results.size()), shapeBytes));
        }
        return bytes;
    }

    [[nodiscard]] static bool acceptsTaggedScalar(HostFunction& function, TypeTag type, std::uint64_t bits) noexcept {
        return function.taggedScalarValidator_ && function.taggedScalarValidator_(type, bits);
    }

    [[nodiscard]] static Result<HostStep> invoke(HostFunction& function, std::span<const ValueView> arguments,
                                                 HostCallMeter& meter) {
        struct ActivityScope {
            HostFunction::ActivityHook* hook;

            explicit ActivityScope(HostFunction::ActivityHook& value) : hook(&value) {
                if (*hook) {
                    (*hook)(true);
                }
            }

            ~ActivityScope() {
                if (*hook) {
                    (*hook)(false);
                }
            }
        } scope(function.activityHook_);

        if (auto status = meter.consumeNativeWork(function.descriptor_.baseNativeWork); !status) {
            return std::unexpected(std::move(status).error());
        }

        HostCallContext context(function.descriptor_.name, arguments.size(), function.limits_.maxArguments,
                                function.limits_.maxArgumentStringBytes, function.limits_.maxArgumentBufferBytes,
                                function.limits_.maxResults, function.limits_.maxResultStringBytes,
                                function.limits_.maxResultBufferBytes, function.limits_.maxDiagnosticBytes,
                                function.descriptor_, function.taggedScalarValidator_, meter);
        return function.callback_(context, arguments);
    }
};

} // namespace luax::detail
