#pragma once

#include <luax/Error.hpp>
#include <luax/Host.hpp>
#include <luax/Value.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace luax::bind {

/** Ranking used by the future deterministic overload selector. Lower is better. */
enum class MatchRank : std::uint8_t {
    exact = 0,
    lossless = 1,
    explicit_conversion = 2,
    no_match = 0xff,
};

/**
 * Public conversion extension point. Unsupported types deliberately have no
 * definition; hosts add support by explicitly specializing this template.
 */
template <typename T> struct ValueCodec;

namespace detail {

[[nodiscard]] inline Error codecError(ErrorCode code, std::string_view message, std::size_t diagnosticLimit,
                                      StopReason stopReason = StopReason::none) noexcept {
    try {
        return Error(code, ErrorPhase::execution, std::string(message.substr(0, diagnosticLimit)), stopReason);
    } catch (...) {
        return Error(code, ErrorPhase::execution, {}, stopReason);
    }
}

[[nodiscard]] inline const TaggedScalarType* findTaggedScalarType(std::span<const TaggedScalarType> registry,
                                                                  TypeTag type) noexcept {
    for (const TaggedScalarType& entry : registry) {
        if (entry.type == type) {
            return std::addressof(entry);
        }
    }
    return nullptr;
}

[[nodiscard]] inline bool fitsTaggedScalarWidth(const TaggedScalarType& type, std::uint64_t bits) noexcept {
    return type.bitWidth > 0 && type.bitWidth <= 64 &&
           (type.bitWidth == 64 || bits < (std::uint64_t{1} << type.bitWidth));
}

template <typename Config>
concept RuntimeCodecConfiguration = requires(const Config& config) {
    { config.maxArguments } -> std::convertible_to<std::size_t>;
    { config.maxArgumentStringBytes } -> std::convertible_to<std::size_t>;
    { config.maxArgumentBufferBytes } -> std::convertible_to<std::size_t>;
    { config.maxResults } -> std::convertible_to<std::size_t>;
    { config.maxResultStringBytes } -> std::convertible_to<std::size_t>;
    { config.maxResultBufferBytes } -> std::convertible_to<std::size_t>;
    { config.maxDiagnosticBytes } -> std::convertible_to<std::size_t>;
    { config.taggedScalarTypes.data() } -> std::convertible_to<const TaggedScalarType*>;
    { config.taggedScalarTypes.size() } -> std::convertible_to<std::size_t>;
};

class RuntimeCallCodecAccess;

template <typename T>
concept CodecInteger = std::integral<T> && (!std::same_as<std::remove_cv_t<T>, bool>) && (sizeof(T) <= 8);

template <CodecInteger T> [[nodiscard]] constexpr bool integerFits(std::int64_t value) noexcept {
    if constexpr (std::signed_integral<T>) {
        if constexpr (sizeof(T) >= sizeof(std::int64_t)) {
            return true;
        } else {
            return value >= static_cast<std::int64_t>(std::numeric_limits<T>::min()) &&
                   value <= static_cast<std::int64_t>(std::numeric_limits<T>::max());
        }
    } else {
        return value >= 0 && static_cast<std::uint64_t>(value) <= std::numeric_limits<T>::max();
    }
}

template <std::floating_point Float>
[[nodiscard]] constexpr bool integerExactlyRepresentable(std::int64_t value) noexcept {
    const std::uint64_t magnitude =
        value < 0 ? static_cast<std::uint64_t>(-(value + 1)) + 1 : static_cast<std::uint64_t>(value);
    if (magnitude == 0) {
        return true;
    }
    const int significantBits = static_cast<int>(std::bit_width(magnitude));
    constexpr int digits = std::numeric_limits<Float>::digits;
    if (significantBits <= digits) {
        return true;
    }
    const int discardedBits = significantBits - digits;
    const std::uint64_t discardedMask = (std::uint64_t{1} << discardedBits) - 1;
    return (magnitude & discardedMask) == 0;
}

[[nodiscard]] inline bool numberExactlyRepresentableAsFloat(double value) noexcept {
    if (std::isnan(value)) {
        return false;
    }
    const float narrowed = static_cast<float>(value);
    return static_cast<double>(narrowed) == value;
}

} // namespace detail

/** Borrowed, per-call state used while matching and decoding Host arguments. */
class DecodeContext {
public:
    DecodeContext(std::size_t maxArguments, std::size_t maxArgumentStringBytes, std::size_t maxDiagnosticBytes,
                  std::span<const TaggedScalarType> taggedScalarTypes = {}) noexcept
        : maxArguments_(maxArguments), maxArgumentStringBytes_(maxArgumentStringBytes),
          maxDiagnosticBytes_(maxDiagnosticBytes), taggedScalarTypes_(taggedScalarTypes) {}

    template <detail::RuntimeCodecConfiguration Config>
    [[nodiscard]] static DecodeContext fromRuntimeConfig(const Config& config) noexcept {
        DecodeContext result(static_cast<std::size_t>(config.maxArguments),
            static_cast<std::size_t>(config.maxArgumentStringBytes), static_cast<std::size_t>(config.maxDiagnosticBytes),
            std::span<const TaggedScalarType>(config.taggedScalarTypes.data(), config.taggedScalarTypes.size()));
        result.maxArgumentBufferBytes_ = static_cast<std::size_t>(config.maxArgumentBufferBytes);
        return result;
    }

    [[nodiscard]] static DecodeContext fromHostCallContext(const HostCallContext& context) noexcept {
        DecodeContext result(static_cast<std::size_t>(context.maxArguments()),
                             static_cast<std::size_t>(context.maxArgumentStringBytes()),
                             static_cast<std::size_t>(context.maxDiagnosticBytes()), {}, std::addressof(context), false);
        result.maxArgumentBufferBytes_ = static_cast<std::size_t>(context.maxArgumentBufferBytes());
        return result;
    }

    [[nodiscard]] std::size_t maxArguments() const noexcept {
        return maxArguments_;
    }

    [[nodiscard]] std::size_t maxArgumentStringBytes() const noexcept {
        return maxArgumentStringBytes_;
    }

    [[nodiscard]] std::size_t consumedArgumentStringBytes() const noexcept {
        return consumedArgumentStringBytes_;
    }

    [[nodiscard]] std::size_t maxArgumentBufferBytes() const noexcept {
        return maxArgumentBufferBytes_;
    }

    [[nodiscard]] std::size_t consumedArgumentBufferBytes() const noexcept {
        return consumedArgumentBufferBytes_;
    }

    [[nodiscard]] std::size_t maxDiagnosticBytes() const noexcept {
        return maxDiagnosticBytes_;
    }

    [[nodiscard]] std::span<const TaggedScalarType> taggedScalarTypes() const noexcept {
        return taggedScalarTypes_;
    }

    [[nodiscard]] bool canConsumeArgumentStringBytes(std::size_t bytes) const noexcept {
        return bytes <= maxArgumentStringBytes_ - consumedArgumentStringBytes_;
    }

    [[nodiscard]] Status consumeArgumentStringBytes(std::size_t bytes) noexcept {
        if (!canConsumeArgumentStringBytes(bytes)) {
            return std::unexpected(error(ErrorCode::resource_limit, "argument string limit", StopReason::memory_limit));
        }
        consumedArgumentStringBytes_ += bytes;
        return {};
    }

    [[nodiscard]] Status consumeArgumentBufferBytes(std::size_t bytes) noexcept {
        if (bytes > maxArgumentBufferBytes_ - consumedArgumentBufferBytes_) {
            return std::unexpected(error(ErrorCode::resource_limit, "argument buffer limit", StopReason::memory_limit));
        }
        consumedArgumentBufferBytes_ += bytes;
        return {};
    }

    [[nodiscard]] bool canConsumeArgumentBufferBytes(std::size_t bytes) const noexcept {
        return bytes <= maxArgumentBufferBytes_ - consumedArgumentBufferBytes_;
    }

    [[nodiscard]] Status consumeNativeWork(std::uint64_t units = 1) const noexcept {
        return hostCallContext_ == nullptr ? Status{} : hostCallContext_->consumeNativeWork(units);
    }

    [[nodiscard]] Status consumeConversionBytes(std::uint64_t bytes) const noexcept {
        return hostCallContext_ == nullptr ? Status{} : hostCallContext_->consumeConversionBytes(bytes);
    }

    [[nodiscard]] Status validateArgumentCount(std::size_t count) const noexcept {
        if (count > maxArguments_) {
            return std::unexpected(error(ErrorCode::resource_limit, "argument count limit"));
        }
        return {};
    }

    [[nodiscard]] bool acceptsTaggedScalar(TypeTag type, std::uint64_t bits) const noexcept {
        if (hostCallContext_ != nullptr) {
            return hostCallContext_->acceptsTaggedScalar(type, bits);
        }
        if (runtimePerformsAuthoritativeValidation_) {
            return true;
        }
        const TaggedScalarType* registered = detail::findTaggedScalarType(taggedScalarTypes_, type);
        return registered != nullptr && detail::fitsTaggedScalarWidth(*registered, bits);
    }

    [[nodiscard]] Error error(ErrorCode code, std::string_view message,
                              StopReason stopReason = StopReason::none) const noexcept {
        if (hostCallContext_ != nullptr) {
            const std::uint64_t bytes = static_cast<std::uint64_t>(std::min(message.size(), maxDiagnosticBytes_));
            if (auto status = hostCallContext_->consumeDiagnosticBytes(bytes); !status) {
                return std::move(status).error();
            }
        }
        return detail::codecError(code, message, maxDiagnosticBytes_, stopReason);
    }

private:
    friend class detail::RuntimeCallCodecAccess;

    DecodeContext(std::size_t maxArguments, std::size_t maxArgumentStringBytes, std::size_t maxDiagnosticBytes,
                  std::span<const TaggedScalarType> taggedScalarTypes, const HostCallContext* hostCallContext,
                  bool runtimePerformsAuthoritativeValidation) noexcept
        : maxArguments_(maxArguments), maxArgumentStringBytes_(maxArgumentStringBytes),
          maxDiagnosticBytes_(maxDiagnosticBytes), taggedScalarTypes_(taggedScalarTypes),
          hostCallContext_(hostCallContext),
          runtimePerformsAuthoritativeValidation_(runtimePerformsAuthoritativeValidation) {}

    std::size_t maxArguments_ = 0;
    std::size_t maxArgumentStringBytes_ = 0;
    std::size_t consumedArgumentStringBytes_ = 0;
    std::size_t maxArgumentBufferBytes_ = std::numeric_limits<std::size_t>::max();
    std::size_t consumedArgumentBufferBytes_ = 0;
    std::size_t maxDiagnosticBytes_ = 0;
    std::span<const TaggedScalarType> taggedScalarTypes_;
    const HostCallContext* hostCallContext_ = nullptr;
    bool runtimePerformsAuthoritativeValidation_ = false;
};

/** Borrowed, per-call policy used while encoding detached Host results. */
class EncodeContext {
public:
    EncodeContext(std::size_t maxResults, std::size_t maxResultStringBytes, std::size_t maxDiagnosticBytes,
                  std::span<const TaggedScalarType> taggedScalarTypes = {}) noexcept
        : maxResults_(maxResults), maxResultStringBytes_(maxResultStringBytes), maxDiagnosticBytes_(maxDiagnosticBytes),
          taggedScalarTypes_(taggedScalarTypes) {}

    EncodeContext(std::size_t maxResults, std::size_t maxResultStringBytes,
                  std::size_t maxResultBufferBytes, std::size_t maxDiagnosticBytes,
                  std::span<const TaggedScalarType> taggedScalarTypes) noexcept
        : maxResults_(maxResults), maxResultStringBytes_(maxResultStringBytes),
          maxResultBufferBytes_(maxResultBufferBytes), maxDiagnosticBytes_(maxDiagnosticBytes),
          taggedScalarTypes_(taggedScalarTypes) {}

    template <detail::RuntimeCodecConfiguration Config>
    [[nodiscard]] static EncodeContext fromRuntimeConfig(const Config& config) noexcept {
        EncodeContext result(
            static_cast<std::size_t>(config.maxResults), static_cast<std::size_t>(config.maxResultStringBytes),
            static_cast<std::size_t>(config.maxDiagnosticBytes),
            std::span<const TaggedScalarType>(config.taggedScalarTypes.data(), config.taggedScalarTypes.size()));
        result.maxResultBufferBytes_ = static_cast<std::size_t>(config.maxResultBufferBytes);
        return result;
    }

    [[nodiscard]] static EncodeContext fromHostCallContext(const HostCallContext& context) noexcept {
        EncodeContext result(
            static_cast<std::size_t>(context.maxResults()), static_cast<std::size_t>(context.maxResultStringBytes()),
            static_cast<std::size_t>(context.maxDiagnosticBytes()), {}, std::addressof(context), false);
        result.maxResultBufferBytes_ = static_cast<std::size_t>(context.maxResultBufferBytes());
        return result;
    }

    [[nodiscard]] std::size_t maxResults() const noexcept {
        return maxResults_;
    }

    [[nodiscard]] std::size_t maxResultStringBytes() const noexcept {
        return maxResultStringBytes_;
    }

    [[nodiscard]] std::size_t maxResultBufferBytes() const noexcept {
        return maxResultBufferBytes_;
    }

    [[nodiscard]] std::size_t maxDiagnosticBytes() const noexcept {
        return maxDiagnosticBytes_;
    }

    [[nodiscard]] std::span<const TaggedScalarType> taggedScalarTypes() const noexcept {
        return taggedScalarTypes_;
    }

    [[nodiscard]] bool acceptsTaggedScalar(TypeTag type, std::uint64_t bits) const noexcept {
        if (hostCallContext_ != nullptr) {
            return hostCallContext_->acceptsTaggedScalar(type, bits);
        }
        if (runtimePerformsAuthoritativeValidation_) {
            return true;
        }
        const TaggedScalarType* registered = detail::findTaggedScalarType(taggedScalarTypes_, type);
        return registered != nullptr && detail::fitsTaggedScalarWidth(*registered, bits);
    }

    [[nodiscard]] Error error(ErrorCode code, std::string_view message,
                              StopReason stopReason = StopReason::none) const noexcept {
        if (hostCallContext_ != nullptr) {
            const std::uint64_t bytes = static_cast<std::uint64_t>(std::min(message.size(), maxDiagnosticBytes_));
            if (auto status = hostCallContext_->consumeDiagnosticBytes(bytes); !status) {
                return std::move(status).error();
            }
        }
        return detail::codecError(code, message, maxDiagnosticBytes_, stopReason);
    }

    [[nodiscard]] Status consumeNativeWork(std::uint64_t units = 1) const noexcept {
        return hostCallContext_ == nullptr ? Status{} : hostCallContext_->consumeNativeWork(units);
    }

    [[nodiscard]] Status consumeConversionBytes(std::uint64_t bytes) const noexcept {
        return hostCallContext_ == nullptr ? Status{} : hostCallContext_->consumeConversionBytes(bytes);
    }

private:
    friend class detail::RuntimeCallCodecAccess;

    EncodeContext(std::size_t maxResults, std::size_t maxResultStringBytes, std::size_t maxDiagnosticBytes,
                  std::span<const TaggedScalarType> taggedScalarTypes, const HostCallContext* hostCallContext,
                  bool runtimePerformsAuthoritativeValidation) noexcept
        : maxResults_(maxResults), maxResultStringBytes_(maxResultStringBytes), maxDiagnosticBytes_(maxDiagnosticBytes),
          taggedScalarTypes_(taggedScalarTypes), hostCallContext_(hostCallContext),
          runtimePerformsAuthoritativeValidation_(runtimePerformsAuthoritativeValidation) {}

    std::size_t maxResults_ = 0;
    std::size_t maxResultStringBytes_ = 0;
    std::size_t maxResultBufferBytes_ = std::numeric_limits<std::size_t>::max();
    std::size_t maxDiagnosticBytes_ = 0;
    std::span<const TaggedScalarType> taggedScalarTypes_;
    const HostCallContext* hostCallContext_ = nullptr;
    bool runtimePerformsAuthoritativeValidation_ = false;
};

namespace detail {

/** Internal bridge used only while Isolate::call performs the authoritative validation. */
class RuntimeCallCodecAccess {
public:
    [[nodiscard]] static EncodeContext argumentContext() noexcept {
        return EncodeContext(unlimited, unlimited, localDiagnosticLimit, {}, nullptr, true);
    }

    [[nodiscard]] static DecodeContext resultContext() noexcept {
        return DecodeContext(unlimited, unlimited, localDiagnosticLimit, {}, nullptr, true);
    }

private:
    static constexpr std::size_t unlimited = std::numeric_limits<std::size_t>::max();
    static constexpr std::size_t localDiagnosticLimit = 4096;
};

} // namespace detail

/** Transactional owner for the detached values produced by one Host return. */
class ReturnSink {
public:
    struct Checkpoint {
    private:
        friend class ReturnSink;

        constexpr Checkpoint(const ReturnSink* ownerValue, std::size_t valueCountValue,
                             std::size_t stringBytesValue, std::size_t bufferBytesValue) noexcept
            : owner(ownerValue), valueCount(valueCountValue), stringBytes(stringBytesValue),
              bufferBytes(bufferBytesValue) {}

        const ReturnSink* owner = nullptr;
        std::size_t valueCount = 0;
        std::size_t stringBytes = 0;
        std::size_t bufferBytes = 0;
    };

    ReturnSink() = default;
    ReturnSink(const ReturnSink&) = delete;
    ReturnSink& operator=(const ReturnSink&) = delete;
    ReturnSink(ReturnSink&&) = delete;
    ReturnSink& operator=(ReturnSink&&) = delete;

    [[nodiscard]] std::size_t size() const noexcept {
        return values_.size();
    }

    [[nodiscard]] bool empty() const noexcept {
        return values_.empty();
    }

    [[nodiscard]] std::size_t stringBytes() const noexcept {
        return stringBytes_;
    }

    [[nodiscard]] std::size_t bufferBytes() const noexcept {
        return bufferBytes_;
    }

    [[nodiscard]] std::span<const OwnedValue> values() const noexcept {
        return values_;
    }

    [[nodiscard]] Checkpoint checkpoint() const noexcept {
        return Checkpoint{this, values_.size(), stringBytes_, bufferBytes_};
    }

    void rollback(Checkpoint checkpoint) noexcept {
        if (checkpoint.owner == this && checkpoint.valueCount <= values_.size() &&
            checkpoint.stringBytes <= stringBytes_ && checkpoint.bufferBytes <= bufferBytes_) {
            values_.resize(checkpoint.valueCount);
            stringBytes_ = checkpoint.stringBytes;
            bufferBytes_ = checkpoint.bufferBytes;
        }
    }

    [[nodiscard]] Status push(OwnedValue value, EncodeContext& context) noexcept {
        std::size_t addedStringBytes = 0;
        std::size_t addedBufferBytes = 0;
        if (const std::string* text = value.stringIf()) {
            addedStringBytes = text->size();
        }
        if (const Buffer* buffer = value.bufferIf()) {
            addedBufferBytes = buffer->size();
        }
        if (auto status = preflight(value.kind(), addedStringBytes, addedBufferBytes, value.taggedScalarIf(), context);
            !status) {
            return status;
        }
        const HostValueMeasure measure = measureHostValue(value.view());
        if (auto status = context.consumeNativeWork(); !status) {
            return status;
        }
        if (auto status = context.consumeConversionBytes(measure.valueBytes); !status) {
            return status;
        }
        try {
            values_.push_back(std::move(value));
            stringBytes_ += addedStringBytes;
            bufferBytes_ += addedBufferBytes;
            return {};
        } catch (const std::bad_alloc&) {
            return std::unexpected(
                context.error(ErrorCode::resource_limit, "result allocation", StopReason::memory_limit));
        } catch (...) {
            return std::unexpected(context.error(ErrorCode::internal_error, "result sink failure"));
        }
    }

    [[nodiscard]] Status pushString(std::string_view value, EncodeContext& context) noexcept {
        if (auto status = preflight(ValueKind::string, value.size(), 0, nullptr, context); !status) {
            return status;
        }
        const HostValueMeasure measure = measureHostValue(ValueKind::string, static_cast<std::uint64_t>(value.size()));
        if (auto status = context.consumeNativeWork(); !status) {
            return status;
        }
        if (auto status = context.consumeConversionBytes(measure.valueBytes); !status) {
            return status;
        }
        try {
            values_.push_back(OwnedValue::string(std::string(value)));
            stringBytes_ += value.size();
            return {};
        } catch (const std::bad_alloc&) {
            return std::unexpected(
                context.error(ErrorCode::resource_limit, "result allocation", StopReason::memory_limit));
        } catch (...) {
            return std::unexpected(context.error(ErrorCode::internal_error, "result sink failure"));
        }
    }

    [[nodiscard]] Status pushBuffer(std::span<const std::byte> value, EncodeContext& context) noexcept {
        if (auto status = preflight(ValueKind::buffer, 0, value.size(), nullptr, context); !status) {
            return status;
        }
        const HostValueMeasure measure =
            measureHostValue(ValueKind::buffer, static_cast<std::uint64_t>(value.size()));
        if (auto status = context.consumeNativeWork(); !status) {
            return status;
        }
        if (auto status = context.consumeConversionBytes(measure.valueBytes); !status) {
            return status;
        }
        try {
            values_.push_back(OwnedValue::buffer(Buffer(value.begin(), value.end())));
            bufferBytes_ += value.size();
            return {};
        } catch (const std::bad_alloc&) {
            return std::unexpected(
                context.error(ErrorCode::resource_limit, "result allocation", StopReason::memory_limit));
        } catch (...) {
            return std::unexpected(context.error(ErrorCode::internal_error, "result sink failure"));
        }
    }

    [[nodiscard]] std::vector<OwnedValue> release() && noexcept {
        stringBytes_ = 0;
        bufferBytes_ = 0;
        return std::move(values_);
    }

private:
    [[nodiscard]] Status preflight(ValueKind kind, std::size_t addedStringBytes, std::size_t addedBufferBytes,
                                   const TaggedScalar* tagged,
                                   EncodeContext& context) const noexcept {
        if (values_.size() >= context.maxResults()) {
            return std::unexpected(context.error(ErrorCode::resource_limit, "result count limit"));
        }
        if (kind == ValueKind::string && (stringBytes_ > context.maxResultStringBytes() ||
                                          addedStringBytes > context.maxResultStringBytes() - stringBytes_)) {
            return std::unexpected(
                context.error(ErrorCode::resource_limit, "result string limit", StopReason::memory_limit));
        }
        if (kind == ValueKind::buffer && (bufferBytes_ > context.maxResultBufferBytes() ||
                                         addedBufferBytes > context.maxResultBufferBytes() - bufferBytes_)) {
            return std::unexpected(
                context.error(ErrorCode::resource_limit, "result buffer limit", StopReason::memory_limit));
        }
        if (kind == ValueKind::tagged_scalar &&
            (tagged == nullptr || !context.acceptsTaggedScalar(tagged->type, tagged->bits))) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "invalid tagged scalar"));
        }
        return {};
    }

    std::vector<OwnedValue> values_;
    std::size_t stringBytes_ = 0;
    std::size_t bufferBytes_ = 0;
};

template <> struct ValueCodec<std::nullptr_t> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext&) noexcept {
        return value.isNil() ? MatchRank::exact : MatchRank::no_match;
    }

    [[nodiscard]] static Result<std::nullptr_t> decode(ValueView value, DecodeContext& context) noexcept {
        if (!value.isNil()) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "expected nil"));
        }
        return nullptr;
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, std::nullptr_t, EncodeContext& context) noexcept {
        return sink.push(OwnedValue::nil(), context);
    }
};

template <> struct ValueCodec<std::monostate> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept {
        return ValueCodec<std::nullptr_t>::match(value, context);
    }

    [[nodiscard]] static Result<std::monostate> decode(ValueView value, DecodeContext& context) noexcept {
        if (auto nil = ValueCodec<std::nullptr_t>::decode(value, context); !nil) {
            return std::unexpected(std::move(nil).error());
        }
        return std::monostate{};
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, std::monostate, EncodeContext& context) noexcept {
        return ValueCodec<std::nullptr_t>::encode(sink, nullptr, context);
    }
};

template <> struct ValueCodec<bool> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext&) noexcept {
        return value.kind() == ValueKind::boolean ? MatchRank::exact : MatchRank::no_match;
    }

    [[nodiscard]] static Result<bool> decode(ValueView value, DecodeContext& context) noexcept {
        if (const bool* decoded = value.booleanIf()) {
            return *decoded;
        }
        return std::unexpected(context.error(ErrorCode::unsupported_value, "expected boolean"));
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, bool value, EncodeContext& context) noexcept {
        return sink.push(OwnedValue::boolean(value), context);
    }
};

template <typename T>
    requires detail::CodecInteger<T>
struct ValueCodec<T> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext&) noexcept {
        const std::int64_t* integer = value.integerIf();
        if (integer == nullptr || !detail::integerFits<T>(*integer)) {
            return MatchRank::no_match;
        }
        return std::same_as<T, std::int64_t> ? MatchRank::exact : MatchRank::lossless;
    }

    [[nodiscard]] static Result<T> decode(ValueView value, DecodeContext& context) noexcept {
        const std::int64_t* integer = value.integerIf();
        if (integer == nullptr) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "expected integer"));
        }
        if (!detail::integerFits<T>(*integer)) {
            return std::unexpected(context.error(ErrorCode::integer_overflow, "integer range"));
        }
        return static_cast<T>(*integer);
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, T value, EncodeContext& context) noexcept {
        if constexpr (std::unsigned_integral<T>) {
            if (static_cast<std::uint64_t>(value) >
                static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                return std::unexpected(context.error(ErrorCode::precision_loss, "unsigned integer"));
            }
        }
        return sink.push(OwnedValue::integer(static_cast<std::int64_t>(value)), context);
    }
};

template <> struct ValueCodec<double> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext&) noexcept {
        if (value.numberIf() != nullptr) {
            return MatchRank::exact;
        }
        const std::int64_t* integer = value.integerIf();
        return integer != nullptr && detail::integerExactlyRepresentable<double>(*integer) ? MatchRank::lossless
                                                                                           : MatchRank::no_match;
    }

    [[nodiscard]] static Result<double> decode(ValueView value, DecodeContext& context) noexcept {
        if (const double* number = value.numberIf()) {
            return *number;
        }
        if (const std::int64_t* integer = value.integerIf()) {
            if (!detail::integerExactlyRepresentable<double>(*integer)) {
                return std::unexpected(context.error(ErrorCode::precision_loss, "integer to number"));
            }
            return static_cast<double>(*integer);
        }
        return std::unexpected(context.error(ErrorCode::unsupported_value, "expected number"));
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, double value, EncodeContext& context) noexcept {
        return sink.push(OwnedValue::number(value), context);
    }
};

template <> struct ValueCodec<float> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext&) noexcept {
        if (const double* number = value.numberIf()) {
            return detail::numberExactlyRepresentableAsFloat(*number) ? MatchRank::lossless : MatchRank::no_match;
        }
        const std::int64_t* integer = value.integerIf();
        return integer != nullptr && detail::integerExactlyRepresentable<float>(*integer) ? MatchRank::lossless
                                                                                          : MatchRank::no_match;
    }

    [[nodiscard]] static Result<float> decode(ValueView value, DecodeContext& context) noexcept {
        if (const double* number = value.numberIf()) {
            if (!detail::numberExactlyRepresentableAsFloat(*number)) {
                return std::unexpected(context.error(ErrorCode::precision_loss, "number to float"));
            }
            return static_cast<float>(*number);
        }
        if (const std::int64_t* integer = value.integerIf()) {
            if (!detail::integerExactlyRepresentable<float>(*integer)) {
                return std::unexpected(context.error(ErrorCode::precision_loss, "integer to float"));
            }
            return static_cast<float>(*integer);
        }
        return std::unexpected(context.error(ErrorCode::unsupported_value, "expected number"));
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, float value, EncodeContext& context) noexcept {
        return sink.push(OwnedValue::number(static_cast<double>(value)), context);
    }
};

template <> struct ValueCodec<std::string_view> {
    static constexpr bool borrows_value = true;

    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept {
        const std::string* text = value.stringIf();
        return text != nullptr && context.canConsumeArgumentStringBytes(text->size()) ? MatchRank::exact
                                                                                      : MatchRank::no_match;
    }

    [[nodiscard]] static Result<std::string_view> decode(ValueView value, DecodeContext& context) noexcept {
        const std::string* text = value.stringIf();
        if (text == nullptr) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "expected string"));
        }
        if (auto status = context.consumeArgumentStringBytes(text->size()); !status) {
            return std::unexpected(std::move(status).error());
        }
        return std::string_view(*text);
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, std::string_view value, EncodeContext& context) noexcept {
        return sink.pushString(value, context);
    }
};

template <> struct ValueCodec<std::string> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept {
        return ValueCodec<std::string_view>::match(value, context);
    }

    [[nodiscard]] static Result<std::string> decode(ValueView value, DecodeContext& context) noexcept {
        auto borrowed = ValueCodec<std::string_view>::decode(value, context);
        if (!borrowed) {
            return std::unexpected(std::move(borrowed).error());
        }
        try {
            return std::string(*borrowed);
        } catch (const std::bad_alloc&) {
            return std::unexpected(
                context.error(ErrorCode::resource_limit, "string allocation", StopReason::memory_limit));
        } catch (...) {
            return std::unexpected(context.error(ErrorCode::internal_error, "string copy failure"));
        }
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, const std::string& value, EncodeContext& context) noexcept {
        return sink.pushString(value, context);
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, std::string&& value, EncodeContext& context) noexcept {
        return sink.push(OwnedValue::string(std::move(value)), context);
    }
};

template <> struct ValueCodec<Buffer> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext&) noexcept {
        return value.bufferIf() != nullptr ? MatchRank::exact : MatchRank::no_match;
    }

    [[nodiscard]] static Result<Buffer> decode(ValueView value, DecodeContext& context) noexcept {
        const Buffer* buffer = value.bufferIf();
        if (buffer == nullptr) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "expected buffer"));
        }
        if (auto status = context.consumeArgumentBufferBytes(buffer->size()); !status) {
            return std::unexpected(std::move(status).error());
        }
        try {
            return *buffer;
        } catch (const std::bad_alloc&) {
            return std::unexpected(
                context.error(ErrorCode::resource_limit, "buffer allocation", StopReason::memory_limit));
        } catch (...) {
            return std::unexpected(context.error(ErrorCode::internal_error, "buffer copy failure"));
        }
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, const Buffer& value, EncodeContext& context) noexcept {
        return sink.pushBuffer(value, context);
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, Buffer&& value, EncodeContext& context) noexcept {
        return sink.push(OwnedValue::buffer(std::move(value)), context);
    }
};

template <> struct ValueCodec<TaggedScalar> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept {
        const TaggedScalar* tagged = value.taggedScalarIf();
        return tagged != nullptr && context.acceptsTaggedScalar(tagged->type, tagged->bits) ? MatchRank::exact
                                                                                            : MatchRank::no_match;
    }

    [[nodiscard]] static Result<TaggedScalar> decode(ValueView value, DecodeContext& context) noexcept {
        const TaggedScalar* tagged = value.taggedScalarIf();
        if (tagged == nullptr) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "expected tagged scalar"));
        }
        if (!context.acceptsTaggedScalar(tagged->type, tagged->bits)) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "invalid tagged scalar"));
        }
        return *tagged;
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, TaggedScalar value, EncodeContext& context) noexcept {
        return sink.push(OwnedValue::taggedScalar(value), context);
    }
};

template <typename T>
concept ValueDecodable = requires(ValueView value, const DecodeContext& matchContext, DecodeContext& decodeContext) {
    { ValueCodec<std::remove_cvref_t<T>>::match(value, matchContext) } noexcept -> std::same_as<MatchRank>;
    {
        ValueCodec<std::remove_cvref_t<T>>::decode(value, decodeContext)
    } noexcept -> std::same_as<Result<std::remove_cvref_t<T>>>;
};

template <typename T>
concept ValueEncodable = requires(ReturnSink& sink, T&& value, EncodeContext& context) {
    {
        ValueCodec<std::remove_cvref_t<T>>::encode(sink, std::forward<T>(value), context)
    } noexcept -> std::same_as<Status>;
};

/** True when decoding T borrows storage owned by the input ValueView. */
template <typename T>
inline constexpr bool valueDecodeBorrows = [] {
    using Codec = ValueCodec<std::remove_cvref_t<T>>;
    if constexpr (requires { Codec::borrows_value; }) {
        return static_cast<bool>(Codec::borrows_value);
    } else {
        return false;
    }
}();

template <typename T>
    requires ValueDecodable<T>
[[nodiscard]] MatchRank matchValue(ValueView value, const DecodeContext& context) noexcept {
    return ValueCodec<std::remove_cvref_t<T>>::match(value, context);
}

template <typename T>
    requires ValueDecodable<T>
[[nodiscard]] Result<std::remove_cvref_t<T>> decodeValue(ValueView value, DecodeContext& context) noexcept {
    if (auto status = context.consumeNativeWork(); !status) {
        return std::unexpected(std::move(status).error());
    }
    if (auto status = context.consumeConversionBytes(measureHostValue(value).valueBytes); !status) {
        return std::unexpected(std::move(status).error());
    }
    return ValueCodec<std::remove_cvref_t<T>>::decode(value, context);
}

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4702) // False positive for some inlined codec specializations in Release builds.
#endif
template <typename T>
    requires ValueEncodable<T>
[[nodiscard]] Status encodeValue(ReturnSink& sink, T&& value, EncodeContext& context) noexcept {
    return ValueCodec<std::remove_cvref_t<T>>::encode(sink, std::forward<T>(value), context);
}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

template <typename T>
    requires std::is_scoped_enum_v<T> && detail::CodecInteger<std::underlying_type_t<T>>
struct ValueCodec<T> {
    using underlying_type = std::underlying_type_t<T>;

    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept {
        const MatchRank rank = ValueCodec<underlying_type>::match(value, context);
        return rank == MatchRank::no_match ? rank : MatchRank::lossless;
    }

    [[nodiscard]] static Result<T> decode(ValueView value, DecodeContext& context) noexcept {
        auto underlying = ValueCodec<underlying_type>::decode(value, context);
        if (!underlying) {
            return std::unexpected(std::move(underlying).error());
        }
        return static_cast<T>(*underlying);
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, T value, EncodeContext& context) noexcept {
        return ValueCodec<underlying_type>::encode(sink, static_cast<underlying_type>(value), context);
    }
};

template <typename T> struct ValueCodec<std::optional<T>> {
    static constexpr bool borrows_value = valueDecodeBorrows<T>;

    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept
        requires ValueDecodable<T>
    {
        return value.isNil() ? MatchRank::exact : matchValue<T>(value, context);
    }

    [[nodiscard]] static Result<std::optional<T>> decode(ValueView value, DecodeContext& context) noexcept
        requires ValueDecodable<T>
    {
        if (value.isNil()) {
            return std::optional<T>{};
        }
        auto decoded = decodeValue<T>(value, context);
        if (!decoded) {
            return std::unexpected(std::move(decoded).error());
        }
        try {
            return std::optional<T>(std::in_place, std::move(*decoded));
        } catch (const std::bad_alloc&) {
            return std::unexpected(
                context.error(ErrorCode::resource_limit, "optional allocation", StopReason::memory_limit));
        } catch (...) {
            return std::unexpected(context.error(ErrorCode::internal_error, "optional construction"));
        }
    }

    template <typename Optional>
        requires std::same_as<std::remove_cvref_t<Optional>, std::optional<T>> &&
                 ValueEncodable<decltype(*std::declval<Optional>())>
    [[nodiscard]] static Status encode(ReturnSink& sink, Optional&& value, EncodeContext& context) noexcept {
        if (!value) {
            return ValueCodec<std::nullptr_t>::encode(sink, nullptr, context);
        }
        const ReturnSink::Checkpoint checkpoint = sink.checkpoint();
        Status status = encodeValue(sink, *std::forward<Optional>(value), context);
        if (!status) {
            sink.rollback(checkpoint);
        }
        return status;
    }
};

/**
 * Reusable implementation for a Host strong ID. A host keeps ValueCodec<T> as
 * the sole extension point by deriving its specialization from this helper.
 */
template <typename T, TypeTag Tag, auto FromBits, auto ToBits> struct TaggedScalarCodec {
    static_assert(std::is_nothrow_invocable_r_v<T, decltype(FromBits), std::uint64_t>);
    static_assert(std::is_nothrow_invocable_r_v<std::uint64_t, decltype(ToBits), const T&>);
    static constexpr HostValueShape descriptor_shape{HostValueShapeKind::tagged_scalar, Tag, false};

    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept {
        const TaggedScalar* tagged = value.taggedScalarIf();
        return tagged != nullptr && tagged->type == Tag && context.acceptsTaggedScalar(Tag, tagged->bits)
                   ? MatchRank::exact
                   : MatchRank::no_match;
    }

    [[nodiscard]] static Result<T> decode(ValueView value, DecodeContext& context) noexcept {
        const TaggedScalar* tagged = value.taggedScalarIf();
        if (tagged == nullptr || tagged->type != Tag) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "tagged scalar type"));
        }
        if (!context.acceptsTaggedScalar(Tag, tagged->bits)) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "invalid tagged scalar"));
        }
        return std::invoke(FromBits, tagged->bits);
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, const T& value, EncodeContext& context) noexcept {
        return ValueCodec<TaggedScalar>::encode(sink, TaggedScalar{Tag, std::invoke(ToBits, value)}, context);
    }
};

template <> struct ValueCodec<ValueView> {
    static constexpr bool borrows_value = true;

    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept {
        switch (value.kind()) {
        case ValueKind::string: {
            const std::string* text = value.stringIf();
            return context.canConsumeArgumentStringBytes(text->size()) ? MatchRank::exact : MatchRank::no_match;
        }
        case ValueKind::tagged_scalar: {
            const TaggedScalar* tagged = value.taggedScalarIf();
            return context.acceptsTaggedScalar(tagged->type, tagged->bits) ? MatchRank::exact : MatchRank::no_match;
        }
        case ValueKind::nil:
        case ValueKind::boolean:
        case ValueKind::number:
        case ValueKind::integer:
            return MatchRank::exact;
        case ValueKind::buffer:
            return context.canConsumeArgumentBufferBytes(value.bufferIf()->size()) ? MatchRank::exact
                                                                                   : MatchRank::no_match;
        case ValueKind::object_handle:
            return value.objectHandleIf()->structurallyValid() ? MatchRank::exact : MatchRank::no_match;
        }
        return MatchRank::no_match;
    }

    [[nodiscard]] static Result<ValueView> decode(ValueView value, DecodeContext& context) noexcept {
        if (const std::string* text = value.stringIf()) {
            if (auto status = context.consumeArgumentStringBytes(text->size()); !status) {
                return std::unexpected(std::move(status).error());
            }
        } else if (const Buffer* buffer = value.bufferIf()) {
            if (auto status = context.consumeArgumentBufferBytes(buffer->size()); !status) {
                return std::unexpected(std::move(status).error());
            }
        } else if (const TaggedScalar* tagged = value.taggedScalarIf();
                   tagged != nullptr && !context.acceptsTaggedScalar(tagged->type, tagged->bits)) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "invalid tagged scalar"));
        } else if (const ObjectHandle* handle = value.objectHandleIf();
                   handle != nullptr && !handle->structurallyValid()) {
            return std::unexpected(context.error(ErrorCode::stale_handle, "invalid object handle"));
        }
        return value;
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, ValueView value, EncodeContext& context) noexcept {
        switch (value.kind()) {
        case ValueKind::nil:
            return ValueCodec<std::nullptr_t>::encode(sink, nullptr, context);
        case ValueKind::boolean:
            return ValueCodec<bool>::encode(sink, *value.booleanIf(), context);
        case ValueKind::number:
            return ValueCodec<double>::encode(sink, *value.numberIf(), context);
        case ValueKind::string:
            return ValueCodec<std::string_view>::encode(sink, *value.stringIf(), context);
        case ValueKind::integer:
            return ValueCodec<std::int64_t>::encode(sink, *value.integerIf(), context);
        case ValueKind::tagged_scalar:
            return ValueCodec<TaggedScalar>::encode(sink, *value.taggedScalarIf(), context);
        case ValueKind::buffer:
            return ValueCodec<Buffer>::encode(sink, *value.bufferIf(), context);
        case ValueKind::object_handle:
            return sink.push(OwnedValue::objectHandle(*value.objectHandleIf()), context);
        }
        return std::unexpected(context.error(ErrorCode::unsupported_value, "unsupported value"));
    }
};

template <> struct ValueCodec<OwnedValue> {
    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext& context) noexcept {
        return ValueCodec<ValueView>::match(value, context);
    }

    [[nodiscard]] static Result<OwnedValue> decode(ValueView value, DecodeContext& context) noexcept {
        switch (value.kind()) {
        case ValueKind::nil:
            return OwnedValue::nil();
        case ValueKind::boolean:
            return OwnedValue::boolean(*value.booleanIf());
        case ValueKind::number:
            return OwnedValue::number(*value.numberIf());
        case ValueKind::string: {
            auto text = ValueCodec<std::string>::decode(value, context);
            if (!text) {
                return std::unexpected(std::move(text).error());
            }
            return OwnedValue::string(std::move(*text));
        }
        case ValueKind::integer:
            return OwnedValue::integer(*value.integerIf());
        case ValueKind::tagged_scalar: {
            auto tagged = ValueCodec<TaggedScalar>::decode(value, context);
            if (!tagged) {
                return std::unexpected(std::move(tagged).error());
            }
            return OwnedValue::taggedScalar(*tagged);
        }
        case ValueKind::buffer: {
            auto buffer = ValueCodec<Buffer>::decode(value, context);
            if (!buffer) {
                return std::unexpected(std::move(buffer).error());
            }
            return OwnedValue::buffer(std::move(*buffer));
        }
        case ValueKind::object_handle:
            if (!value.objectHandleIf()->structurallyValid()) {
                return std::unexpected(context.error(ErrorCode::stale_handle, "invalid object handle"));
            }
            return OwnedValue::objectHandle(*value.objectHandleIf());
        }
        return std::unexpected(context.error(ErrorCode::unsupported_value, "unsupported value"));
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, const OwnedValue& value, EncodeContext& context) noexcept {
        return ValueCodec<ValueView>::encode(sink, value.view(), context);
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, OwnedValue&& value, EncodeContext& context) noexcept {
        return sink.push(std::move(value), context);
    }
};

} // namespace luax::bind
