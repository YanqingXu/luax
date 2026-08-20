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
                     TaggedScalarValidator taggedScalarValidator, HostRetainedValueStore* retainedValueStore,
                     std::uint32_t moduleSlot, std::uint32_t moduleGeneration) {
        function.descriptor_.name = std::move(name);
        function.limits_ = HostFunction::Limits{
            limits.maxArguments,       limits.maxArgumentStringBytes, limits.maxArgumentBufferBytes,
            limits.maxResults,         limits.maxResultStringBytes,   limits.maxResultBufferBytes,
            limits.maxDiagnosticBytes,
        };
        function.activityHook_ = std::move(activityHook);
        function.taggedScalarValidator_ = std::move(taggedScalarValidator);
        function.retainedValueStore_ = retainedValueStore;
        function.moduleSlot_ = moduleSlot;
        function.moduleGeneration_ = moduleGeneration;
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

    static void setCapability(HostFunction& function, std::uint64_t capability) noexcept {
        function.descriptor_.capability = capability;
    }

    [[nodiscard]] static HostFunction&& takeFunction(HostClassMember& member) noexcept {
        return std::move(member.function_);
    }

    [[nodiscard]] static HostFunction&& takeSetter(HostClassMember& member) noexcept {
        return std::move(member.setter_);
    }

    [[nodiscard]] static std::vector<HostClassMember>& classMembers(HostClass& hostClass) noexcept {
        return hostClass.members_;
    }

    [[nodiscard]] static std::vector<HostNamespaceEntry>& namespaceEntries(HostNamespace& hostNamespace) noexcept {
        return hostNamespace.entries_;
    }

    [[nodiscard]] static HostFunction&& takeFunction(HostNamespaceEntry& entry) noexcept {
        return std::move(entry.function_);
    }

    [[nodiscard]] static std::uint64_t descriptorStorageBytes(const HostFunction& function,
                                                              std::string_view boundName) noexcept {
        return descriptorStorageBytes(function, static_cast<std::uint64_t>(boundName.size()));
    }

    [[nodiscard]] static std::uint64_t descriptorStorageBytes(const HostFunction& function,
                                                              std::uint64_t boundNameBytes) noexcept {
        constexpr std::uint64_t fixedBytes = sizeof(std::uint64_t) * 3;
        constexpr std::uint64_t signatureBytes = sizeof(std::uint64_t) * 2 + sizeof(std::uint8_t);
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

        std::uint64_t bytes = addSaturated(fixedBytes, boundNameBytes);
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
                                function.descriptor_, function.taggedScalarValidator_, meter,
                                function.retainedValueStore_, function.moduleSlot_, function.moduleGeneration_);
        return function.callback_(context, arguments);
    }
};

} // namespace luax::detail
