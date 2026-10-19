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
    luax::usize maxArguments = 0;
    luax::usize maxArgumentStringBytes = 0;
    luax::usize maxArgumentBufferBytes = 0;
    luax::usize maxResults = 0;
    luax::usize maxResultStringBytes = 0;
    luax::usize maxResultBufferBytes = 0;
    luax::usize maxDiagnosticBytes = 0;
};

class HostFunctionAccess {
public:
    using ActivityHook = HostFunction::ActivityHook;
    using TaggedScalarValidator = HostFunction::TaggedScalarValidator;

    static void bind(HostFunction& function, luax::Str name, HostFunctionLimits limits, ActivityHook activityHook,
                     TaggedScalarValidator taggedScalarValidator, HostRetainedValueStore* retainedValueStore,
                     luax::u32 moduleSlot, luax::u32 moduleGeneration) {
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

    [[nodiscard]] static luax::StrView name(const HostFunction& function) noexcept {
        return function.descriptor_.name;
    }

    [[nodiscard]] static const HostFunctionDescriptor& descriptor(const HostFunction& function) noexcept {
        return function.descriptor_;
    }

    static void setCapability(HostFunction& function, luax::u64 capability) noexcept {
        function.descriptor_.capability = capability;
    }

    [[nodiscard]] static HostFunction&& takeFunction(HostClassMember& member) noexcept {
        return std::move(member.function_);
    }

    [[nodiscard]] static HostFunction&& takeSetter(HostClassMember& member) noexcept {
        return std::move(member.setter_);
    }

    [[nodiscard]] static luax::Vec<HostClassMember>& classMembers(HostClass& hostClass) noexcept {
        return hostClass.members_;
    }

    [[nodiscard]] static luax::Vec<HostNamespaceEntry>& namespaceEntries(HostNamespace& hostNamespace) noexcept {
        return hostNamespace.entries_;
    }

    [[nodiscard]] static HostFunction&& takeFunction(HostNamespaceEntry& entry) noexcept {
        return std::move(entry.function_);
    }

    [[nodiscard]] static luax::u64 descriptorStorageBytes(const HostFunction& function,
                                                              luax::StrView boundName) noexcept {
        return descriptorStorageBytes(function, static_cast<luax::u64>(boundName.size()));
    }

    [[nodiscard]] static luax::u64 descriptorStorageBytes(const HostFunction& function,
                                                              luax::u64 boundNameBytes) noexcept {
        constexpr luax::u64 fixedBytes = sizeof(luax::u64) * 3;
        constexpr luax::u64 signatureBytes = sizeof(luax::u64) * 2 + sizeof(luax::u8);
        constexpr luax::u64 shapeBytes = 10;
        const auto addSaturated = [](luax::u64 left, luax::u64 right) noexcept {
            return right > std::numeric_limits<luax::u64>::max() - left
                       ? std::numeric_limits<luax::u64>::max()
                       : left + right;
        };
        const auto multiplySaturated = [](luax::u64 left, luax::u64 right) noexcept {
            return left != 0 && right > std::numeric_limits<luax::u64>::max() / left
                       ? std::numeric_limits<luax::u64>::max()
                       : left * right;
        };

        luax::u64 bytes = addSaturated(fixedBytes, boundNameBytes);
        bytes = addSaturated(
            bytes, multiplySaturated(static_cast<luax::u64>(function.descriptor_.signatures.size()),
                                     signatureBytes));
        for (const HostFunctionSignature& signature : function.descriptor_.signatures) {
            bytes = addSaturated(
                bytes, multiplySaturated(static_cast<luax::u64>(signature.arguments.size()), shapeBytes));
            bytes = addSaturated(
                bytes, multiplySaturated(static_cast<luax::u64>(signature.results.size()), shapeBytes));
        }
        return bytes;
    }

    [[nodiscard]] static bool acceptsTaggedScalar(HostFunction& function, TypeTag type, luax::u64 bits) noexcept {
        return function.taggedScalarValidator_ && function.taggedScalarValidator_(type, bits);
    }

    [[nodiscard]] static Result<HostStep> invoke(HostFunction& function, luax::Span<const ValueView> arguments,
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

} // 命名空间 luax::detail
