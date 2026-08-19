#pragma once

#include <luax/bind/AsyncReturn.hpp>
#include <luax/bind/ReturnCodec.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace luax::bind {

namespace detail {
class AsyncCompletionPacketAccess;
}

/** A producer-side snapshot of the limits needed to build one detached completion packet. */
struct AsyncCompletionLimits {
    std::size_t maxResults = 64;
    std::size_t maxResultStringBytes = 1024 * 1024;
    std::size_t maxResultBufferBytes = 1024 * 1024;
    std::size_t maxErrorBytes = 4096;
    TransferValueLimits transferValues;
    std::vector<TaggedScalarType> taggedScalarTypes;

    template <typename Config>
        requires requires(const Config& config) {
            config.maxResults;
            config.maxResultStringBytes;
            config.maxResultBufferBytes;
            config.maxDiagnosticBytes;
            config.awaitRequests.transferValue;
            config.taggedScalarTypes.data();
            config.taggedScalarTypes.size();
            config.taggedScalarTypes.begin();
            config.taggedScalarTypes.end();
        }
    [[nodiscard]] static Result<AsyncCompletionLimits> fromRuntimeConfig(const Config& config) noexcept {
        try {
            AsyncCompletionLimits result;
            result.maxResults = static_cast<std::size_t>(config.maxResults);
            result.maxResultStringBytes = static_cast<std::size_t>(config.maxResultStringBytes);
            result.maxResultBufferBytes = static_cast<std::size_t>(config.maxResultBufferBytes);
            result.maxErrorBytes = static_cast<std::size_t>(config.maxDiagnosticBytes);
            result.transferValues = config.awaitRequests.transferValue;
            result.taggedScalarTypes.assign(config.taggedScalarTypes.begin(), config.taggedScalarTypes.end());
            return result;
        } catch (const std::bad_alloc&) {
            return std::unexpected(Error(ErrorCode::resource_limit, ErrorPhase::configuration, {},
                                         StopReason::memory_limit));
        } catch (...) {
            return std::unexpected(Error(ErrorCode::internal_error, ErrorPhase::configuration, {},
                                         StopReason::runtime_fault));
        }
    }
};

enum class AsyncCompletionPacketKind : std::uint8_t {
    values,
    failure,
};

/** Pointer-free terminal error fields suitable for an application-owned cross-thread queue. */
class AsyncCompletionFailure {
public:
    [[nodiscard]] ErrorCode code() const noexcept {
        return code_;
    }

    [[nodiscard]] ErrorPhase phase() const noexcept {
        return phase_;
    }

    [[nodiscard]] StopReason stopReason() const noexcept {
        return stopReason_;
    }

    [[nodiscard]] const std::string& message() const noexcept {
        return message_;
    }

    [[nodiscard]] const std::string& module() const noexcept {
        return module_;
    }

    [[nodiscard]] const std::optional<SourceLocation>& location() const noexcept {
        return location_;
    }

    [[nodiscard]] const std::optional<BudgetSnapshot>& budget() const noexcept {
        return budget_;
    }

    [[nodiscard]] std::uint64_t logicalBytes() const noexcept {
        return logicalBytes_;
    }

    /** Materialize an owner-thread Error for the existing cancellation path; causes are not transferred. */
    [[nodiscard]] Error toError() const noexcept {
        try {
            return Error(code_, phase_, message_, stopReason_, module_, location_, {}, budget_);
        } catch (...) {
            return Error(code_, phase_, {}, stopReason_, {}, {}, {}, budget_);
        }
    }

private:
    friend class detail::AsyncCompletionPacketAccess;

    ErrorCode code_ = ErrorCode::internal_error;
    ErrorPhase phase_ = ErrorPhase::execution;
    StopReason stopReason_ = StopReason::runtime_fault;
    std::string message_;
    std::string module_;
    std::optional<SourceLocation> location_;
    std::optional<BudgetSnapshot> budget_;
    std::uint64_t logicalBytes_ = 0;
};

struct AsyncCompletionPacketStats {
    std::uint64_t logicalBytes = 0;
    std::uint64_t resultCount = 0;
    std::uint64_t errorBytes = 0;
    TransferValueStats transferValues;
};

/**
 * Move-only data for one application owner-queue entry. It contains no runtime execution
 * object, callback, raw pointer, VM identity, or shared ownership.
 */
class AsyncCompletionPacket {
public:
    using Values = std::vector<TransferValue>;

    AsyncCompletionPacket(const AsyncCompletionPacket&) = delete;
    AsyncCompletionPacket& operator=(const AsyncCompletionPacket&) = delete;
    AsyncCompletionPacket(AsyncCompletionPacket&&) noexcept = default;
    AsyncCompletionPacket& operator=(AsyncCompletionPacket&&) noexcept = default;

    [[nodiscard]] AsyncCompletionPacketKind kind() const noexcept {
        return std::holds_alternative<Values>(outcome_) ? AsyncCompletionPacketKind::values
                                                        : AsyncCompletionPacketKind::failure;
    }

    [[nodiscard]] bool succeeded() const noexcept {
        return kind() == AsyncCompletionPacketKind::values;
    }

    [[nodiscard]] std::span<const TransferValue> values() const noexcept {
        const auto* values = std::get_if<Values>(&outcome_);
        return values == nullptr ? std::span<const TransferValue>() : std::span<const TransferValue>(*values);
    }

    [[nodiscard]] const AsyncCompletionFailure* failureIf() const noexcept {
        return std::get_if<AsyncCompletionFailure>(&outcome_);
    }

    [[nodiscard]] const AsyncCompletionPacketStats& stats() const noexcept {
        return stats_;
    }

private:
    friend class detail::AsyncCompletionPacketAccess;

    explicit AsyncCompletionPacket(Values values, TransferValueStats stats) noexcept
        : outcome_(std::move(values)) {
        stats_.logicalBytes = stats.logicalBytes;
        stats_.resultCount = static_cast<std::uint64_t>(std::get<Values>(outcome_).size());
        stats_.transferValues = stats;
    }

    explicit AsyncCompletionPacket(AsyncCompletionFailure failure) noexcept
        : outcome_(std::move(failure)) {
        stats_.logicalBytes = std::get<AsyncCompletionFailure>(outcome_).logicalBytes();
        stats_.errorBytes = stats_.logicalBytes;
    }

    std::variant<Values, AsyncCompletionFailure> outcome_;
    AsyncCompletionPacketStats stats_;
};

namespace detail {

template <typename T> struct CompletionOptionalTraits {
    static constexpr bool value = false;
};

template <typename T> struct CompletionOptionalTraits<std::optional<T>> {
    static constexpr bool value = true;
    using element_type = T;
};

template <typename T> struct CompletionExpectedTraits {
    static constexpr bool value = false;
};

template <typename T> struct CompletionExpectedTraits<std::expected<T, Error>> {
    static constexpr bool value = true;
    using value_type = T;
};

template <typename T> struct CompletionTupleTraits {
    static constexpr bool value = false;
};

template <typename... T> struct CompletionTupleTraits<std::tuple<T...>> {
    static constexpr bool value = true;

    template <template <typename> typename Predicate>
    static constexpr bool all = (Predicate<T>::value && ...);
};

template <typename Completion> struct CompletionPacketType {
private:
    using Value = std::remove_cvref_t<Completion>;

    [[nodiscard]] static consteval bool accepted() {
        if constexpr (std::is_reference_v<Completion> || valueDecodeBorrows<Value>) {
            return false;
        } else if constexpr (std::is_void_v<Value>) {
            return true;
        } else if constexpr (CompletionOptionalTraits<Value>::value) {
            return CompletionPacketType<typename CompletionOptionalTraits<Value>::element_type>::value &&
                   ValueEncodable<Completion>;
        } else if constexpr (CompletionExpectedTraits<Value>::value) {
            return CompletionPacketType<typename CompletionExpectedTraits<Value>::value_type>::value &&
                   ValueEncodable<Completion>;
        } else if constexpr (CompletionTupleTraits<Value>::value) {
            return CompletionTupleTraits<Value>::template all<CompletionPacketType> &&
                   ValueEncodable<Completion>;
        } else if constexpr (std::same_as<Value, ValueView> || std::same_as<Value, OwnedValue> ||
                             std::same_as<Value, ObjectHandle>) {
            return false;
        } else if constexpr (requires { ValueCodec<Value>::descriptor_shape; }) {
            return ValueCodec<Value>::descriptor_shape.kind != HostValueShapeKind::object_handle &&
                   ValueEncodable<Completion>;
        } else {
            return ValueEncodable<Completion>;
        }
    }

public:
    static constexpr bool value = accepted();
};

[[nodiscard]] inline std::uint64_t addSaturated(std::uint64_t left, std::uint64_t right) noexcept {
    return right > std::numeric_limits<std::uint64_t>::max() - left
               ? std::numeric_limits<std::uint64_t>::max()
               : left + right;
}

} // namespace detail

template <typename Completion>
concept CompletionPacketEncodable = detail::CompletionPacketType<Completion>::value;

namespace detail {

/** Internal construction bridge shared by the validated success and bounded failure paths. */
class AsyncCompletionPacketAccess {
public:
    [[nodiscard]] static AsyncCompletionPacket completed(AsyncCompletionPacket::Values values,
                                                         TransferValueStats stats) noexcept {
        return AsyncCompletionPacket(std::move(values), stats);
    }

    [[nodiscard]] static AsyncCompletionPacket failed(const Error& error,
                                                      const AsyncCompletionLimits& limits) noexcept {
        AsyncCompletionFailure failure;
        failure.code_ = error.code();
        failure.phase_ = error.phase();
        failure.stopReason_ = error.stopReason();
        if (failure.stopReason_ == StopReason::completed || failure.stopReason_ == StopReason::yielded) {
            failure.code_ = ErrorCode::invalid_argument;
            failure.phase_ = ErrorPhase::execution;
            failure.stopReason_ = StopReason::runtime_fault;
        }
        failure.budget_ = error.budget();

        std::size_t remaining = limits.maxErrorBytes;
        const auto copyBounded = [&remaining](const std::string& source) {
            const std::size_t bytes = std::min(source.size(), remaining);
            std::string result(source.data(), bytes);
            remaining -= bytes;
            return result;
        };
        try {
            failure.message_ = copyBounded(error.message());
            failure.module_ = copyBounded(error.module());
            if (error.location()) {
                failure.location_.emplace(
                    SourceLocation{copyBounded(error.location()->source), error.location()->line,
                                   error.location()->column});
            }
        } catch (...) {
            failure.message_.clear();
            failure.module_.clear();
            failure.location_.reset();
        }
        constexpr std::uint64_t fixedBytes = sizeof(std::uint16_t) + sizeof(std::uint8_t) * 2 +
                                             sizeof(std::uint32_t) * 2 + sizeof(std::uint64_t) * 2;
        failure.logicalBytes_ = fixedBytes;
        failure.logicalBytes_ = detail::addSaturated(
            failure.logicalBytes_, static_cast<std::uint64_t>(failure.message_.size()));
        failure.logicalBytes_ = detail::addSaturated(
            failure.logicalBytes_, static_cast<std::uint64_t>(failure.module_.size()));
        if (failure.location_) {
            failure.logicalBytes_ = detail::addSaturated(
                failure.logicalBytes_, static_cast<std::uint64_t>(failure.location_->source.size()));
        }
        return AsyncCompletionPacket(std::move(failure));
    }
};

[[nodiscard]] inline Result<TransferValue> detachCompletionValue(const OwnedValue& value,
                                                                 EncodeContext& context) noexcept {
    try {
        switch (value.kind()) {
        case ValueKind::nil:
            return TransferValue::nil();
        case ValueKind::boolean:
            return TransferValue::boolean(*value.booleanIf());
        case ValueKind::number:
            return TransferValue::number(*value.numberIf());
        case ValueKind::string:
            return TransferValue::string(*value.stringIf());
        case ValueKind::integer:
            return TransferValue::integer(*value.integerIf());
        case ValueKind::tagged_scalar:
            return TransferValue::taggedScalar(*value.taggedScalarIf());
        case ValueKind::buffer:
            return TransferValue::buffer(*value.bufferIf());
        case ValueKind::object_handle:
            return std::unexpected(
                context.error(ErrorCode::unsupported_value, "object handles cannot cross an async completion"));
        }
        return std::unexpected(context.error(ErrorCode::unsupported_value, "unsupported async completion value"));
    } catch (const std::bad_alloc&) {
        return std::unexpected(
            context.error(ErrorCode::resource_limit, "async completion allocation", StopReason::memory_limit));
    } catch (...) {
        return std::unexpected(
            context.error(ErrorCode::internal_error, "async completion conversion", StopReason::runtime_fault));
    }
}

[[nodiscard]] inline Status preflightCompletionValues(std::span<const OwnedValue> values,
                                                      const AsyncCompletionLimits& limits,
                                                      EncodeContext& context) noexcept {
    const TransferValueLimits& transfer = limits.transferValues;
    if ((!values.empty() && transfer.maxDepth < 1) ||
        static_cast<std::uint64_t>(values.size()) > transfer.maxNodes) {
        return std::unexpected(
            context.error(ErrorCode::resource_limit, "async completion node limit", StopReason::memory_limit));
    }

    const std::uint64_t maxStringBytes = std::min(
        transfer.maxStringBytes, static_cast<std::uint64_t>(limits.maxResultStringBytes));
    const std::uint64_t maxBufferBytes = std::min(
        transfer.maxBufferBytes, static_cast<std::uint64_t>(limits.maxResultBufferBytes));
    std::uint64_t logicalBytes = 0;
    std::uint64_t stringBytes = 0;
    std::uint64_t bufferBytes = 0;
    const auto consume = [](std::uint64_t& consumed, std::uint64_t units, std::uint64_t maximum) noexcept {
        if (consumed > maximum || units > maximum - consumed) {
            return false;
        }
        consumed += units;
        return true;
    };

    for (const OwnedValue& value : values) {
        std::uint64_t ownBytes = 0;
        switch (value.kind()) {
        case ValueKind::nil:
            ownBytes = 1;
            break;
        case ValueKind::boolean:
            ownBytes = 2;
            break;
        case ValueKind::number:
        case ValueKind::integer:
            ownBytes = 9;
            break;
        case ValueKind::tagged_scalar:
            ownBytes = 17;
            break;
        case ValueKind::string: {
            const auto bytes = static_cast<std::uint64_t>(value.stringIf()->size());
            if (!consume(stringBytes, bytes, maxStringBytes) ||
                bytes > std::numeric_limits<std::uint64_t>::max() - 9) {
                return std::unexpected(context.error(ErrorCode::resource_limit,
                                                     "async completion string limit",
                                                     StopReason::memory_limit));
            }
            ownBytes = 9 + bytes;
            break;
        }
        case ValueKind::buffer: {
            const auto bytes = static_cast<std::uint64_t>(value.bufferIf()->size());
            if (!consume(bufferBytes, bytes, maxBufferBytes) ||
                bytes > std::numeric_limits<std::uint64_t>::max() - 9) {
                return std::unexpected(context.error(ErrorCode::resource_limit,
                                                     "async completion buffer limit",
                                                     StopReason::memory_limit));
            }
            ownBytes = 9 + bytes;
            break;
        }
        case ValueKind::object_handle:
            return std::unexpected(
                context.error(ErrorCode::unsupported_value, "object handles cannot cross an async completion"));
        }
        if (!consume(logicalBytes, ownBytes, transfer.maxTotalBytes)) {
            return std::unexpected(context.error(ErrorCode::resource_limit,
                                                 "async completion total byte limit",
                                                 StopReason::memory_limit));
        }
    }
    return {};
}

[[nodiscard]] inline AsyncCompletionPacket finishCompletionPacket(ReturnSink& sink, EncodeContext& context,
                                                                  const AsyncCompletionLimits& limits) noexcept {
    try {
        std::vector<OwnedValue> owned = std::move(sink).release();
        if (auto status = preflightCompletionValues(owned, limits, context); !status) {
            return AsyncCompletionPacketAccess::failed(status.error(), limits);
        }
        AsyncCompletionPacket::Values values;
        values.reserve(owned.size());
        for (const OwnedValue& value : owned) {
            auto detached = detachCompletionValue(value, context);
            if (!detached) {
                return AsyncCompletionPacketAccess::failed(detached.error(), limits);
            }
            values.push_back(std::move(*detached));
        }
        TransferValueLimits transferLimits = limits.transferValues;
        transferLimits.maxStringBytes = std::min(
            transferLimits.maxStringBytes, static_cast<std::uint64_t>(limits.maxResultStringBytes));
        transferLimits.maxBufferBytes = std::min(
            transferLimits.maxBufferBytes, static_cast<std::uint64_t>(limits.maxResultBufferBytes));
        auto stats = validateTransferValues(values, transferLimits);
        if (!stats) {
            return AsyncCompletionPacketAccess::failed(stats.error(), limits);
        }
        return AsyncCompletionPacketAccess::completed(std::move(values), *stats);
    } catch (const std::bad_alloc&) {
        const Error error(ErrorCode::resource_limit, ErrorPhase::execution, {}, StopReason::memory_limit);
        return AsyncCompletionPacketAccess::failed(error, limits);
    } catch (...) {
        const Error error(ErrorCode::internal_error, ErrorPhase::execution, {}, StopReason::runtime_fault);
        return AsyncCompletionPacketAccess::failed(error, limits);
    }
}

template <typename Completion>
[[nodiscard]] AsyncCompletionPacket encodeCompletionPacket(Completion&& completion,
                                                           const AsyncCompletionLimits& limits) noexcept {
    EncodeContext context(limits.maxResults, limits.maxResultStringBytes, limits.maxResultBufferBytes,
                          limits.maxErrorBytes,
                          limits.taggedScalarTypes);
    ReturnSink sink;
    Status encoded = encodeReturn(sink, std::forward<Completion>(completion), context);
    if (!encoded) {
        return AsyncCompletionPacketAccess::failed(encoded.error(), limits);
    }
    return finishCompletionPacket(sink, context, limits);
}

[[nodiscard]] inline AsyncCompletionPacket encodeCompletionPacket(const AsyncCompletionLimits& limits) noexcept {
    EncodeContext context(limits.maxResults, limits.maxResultStringBytes, limits.maxResultBufferBytes,
                          limits.maxErrorBytes,
                          limits.taggedScalarTypes);
    ReturnSink sink;
    Status encoded = encodeReturn(sink, context);
    if (!encoded) {
        return AsyncCompletionPacketAccess::failed(encoded.error(), limits);
    }
    return finishCompletionPacket(sink, context, limits);
}

} // namespace detail

/**
 * A handle-free encoder that may be moved to a completion thread. AsyncReturnType ties the input
 * exactly to the completion_type declared by its approved AsyncReturnCodec specialization.
 */
template <AsyncReturnEncodable AsyncReturnType>
    requires CompletionPacketEncodable<AsyncCompletion<AsyncReturnType>>
class AsyncCompletionEncoder {
public:
    using async_return_type = std::remove_cvref_t<AsyncReturnType>;
    using completion_type = AsyncCompletion<async_return_type>;

    explicit AsyncCompletionEncoder(AsyncCompletionLimits limits) noexcept : limits_(std::move(limits)) {}

    AsyncCompletionEncoder(const AsyncCompletionEncoder&) = delete;
    AsyncCompletionEncoder& operator=(const AsyncCompletionEncoder&) = delete;
    AsyncCompletionEncoder(AsyncCompletionEncoder&&) noexcept = default;
    AsyncCompletionEncoder& operator=(AsyncCompletionEncoder&&) noexcept = default;

    template <typename Completion = completion_type>
        requires std::same_as<Completion, completion_type> && (!std::is_void_v<Completion>)
    [[nodiscard]] AsyncCompletionPacket encode(std::type_identity_t<Completion> completion) const noexcept {
        return detail::encodeCompletionPacket(std::move(completion), limits_);
    }

    [[nodiscard]] AsyncCompletionPacket encode() const noexcept
        requires std::is_void_v<completion_type>
    {
        return detail::encodeCompletionPacket(limits_);
    }

    [[nodiscard]] const AsyncCompletionLimits& limits() const noexcept {
        return limits_;
    }

private:
    AsyncCompletionLimits limits_;
};

} // namespace luax::bind
