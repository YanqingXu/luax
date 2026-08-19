#pragma once

#include <luax/Host.hpp>

#include <cstddef>
#include <cstdint>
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
        function.boundName_ = std::move(name);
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
        return function.boundName_;
    }

    [[nodiscard]] static bool acceptsTaggedScalar(HostFunction& function, TypeTag type, std::uint64_t bits) noexcept {
        return function.taggedScalarValidator_ && function.taggedScalarValidator_(type, bits);
    }

    [[nodiscard]] static Result<HostStep> invoke(HostFunction& function, std::span<const ValueView> arguments) {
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

        HostCallContext context(function.boundName_, arguments.size(), function.limits_.maxArguments,
                                function.limits_.maxArgumentStringBytes, function.limits_.maxArgumentBufferBytes,
                                function.limits_.maxResults, function.limits_.maxResultStringBytes,
                                function.limits_.maxResultBufferBytes, function.limits_.maxDiagnosticBytes,
                                function.taggedScalarValidator_);
        return function.callback_(context, arguments);
    }
};

} // namespace luax::detail
