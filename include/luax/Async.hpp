#pragma once

#include <luax/Error.hpp>
#include <luax/Value.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace luax {

enum class TransferValueKind : std::uint8_t {
    nil,
    boolean,
    number,
    string,
    integer,
    tagged_scalar,
    buffer,
    array,
    object,
};

/**
 * Detached, immutable-by-interface data that may be created on a completion thread and moved
 * through an owner queue. It contains no Runtime handle, VM object, raw pointer, or callback.
 */
class TransferValue {
public:
    struct ObjectEntry;
    using Array = std::vector<TransferValue>;

    TransferValue() noexcept = default;

    [[nodiscard]] static TransferValue nil() noexcept {
        return {};
    }

    [[nodiscard]] static TransferValue boolean(bool value) {
        return TransferValue(TransferValueKind::boolean, Scalar(value));
    }

    [[nodiscard]] static TransferValue number(double value) {
        return TransferValue(TransferValueKind::number, Scalar(value));
    }

    [[nodiscard]] static TransferValue string(std::string value) {
        return TransferValue(TransferValueKind::string, Scalar(std::move(value)));
    }

    [[nodiscard]] static TransferValue integer(std::int64_t value) {
        return TransferValue(TransferValueKind::integer, Scalar(value));
    }

    [[nodiscard]] static TransferValue taggedScalar(TypeTag type, std::uint64_t bits) {
        return TransferValue(TransferValueKind::tagged_scalar, Scalar(TaggedScalar{type, bits}));
    }

    [[nodiscard]] static TransferValue taggedScalar(TaggedScalar value) {
        return TransferValue(TransferValueKind::tagged_scalar, Scalar(value));
    }

    [[nodiscard]] static TransferValue buffer(Buffer value) {
        return TransferValue(TransferValueKind::buffer, Scalar(std::move(value)));
    }

    [[nodiscard]] static TransferValue array(Array values) {
        TransferValue result;
        result.kind_ = TransferValueKind::array;
        result.children_ = std::move(values);
        return result;
    }

    /** Sorts object keys canonically and rejects duplicate keys. */
    [[nodiscard]] static Result<TransferValue> object(std::vector<ObjectEntry> entries);

    [[nodiscard]] TransferValueKind kind() const noexcept {
        return kind_;
    }

    [[nodiscard]] bool isNil() const noexcept {
        return kind_ == TransferValueKind::nil;
    }

    [[nodiscard]] const bool* booleanIf() const noexcept {
        return kind_ == TransferValueKind::boolean ? std::get_if<bool>(&scalar_) : nullptr;
    }

    [[nodiscard]] const double* numberIf() const noexcept {
        return kind_ == TransferValueKind::number ? std::get_if<double>(&scalar_) : nullptr;
    }

    [[nodiscard]] const std::string* stringIf() const noexcept {
        return kind_ == TransferValueKind::string ? std::get_if<std::string>(&scalar_) : nullptr;
    }

    [[nodiscard]] const std::int64_t* integerIf() const noexcept {
        return kind_ == TransferValueKind::integer ? std::get_if<std::int64_t>(&scalar_) : nullptr;
    }

    [[nodiscard]] const TaggedScalar* taggedScalarIf() const noexcept {
        return kind_ == TransferValueKind::tagged_scalar ? std::get_if<TaggedScalar>(&scalar_) : nullptr;
    }

    [[nodiscard]] const Buffer* bufferIf() const noexcept {
        return kind_ == TransferValueKind::buffer ? std::get_if<Buffer>(&scalar_) : nullptr;
    }

    [[nodiscard]] const Array* arrayIf() const noexcept {
        return kind_ == TransferValueKind::array ? &children_ : nullptr;
    }

    [[nodiscard]] std::span<const std::string> objectKeys() const noexcept {
        return kind_ == TransferValueKind::object ? std::span<const std::string>(objectKeys_) :
                                                   std::span<const std::string>();
    }

    [[nodiscard]] std::span<const TransferValue> objectValues() const noexcept {
        return kind_ == TransferValueKind::object ? std::span<const TransferValue>(children_) :
                                                   std::span<const TransferValue>();
    }

    [[nodiscard]] bool operator==(const TransferValue& other) const noexcept {
        if (kind_ != other.kind_) {
            return false;
        }
        switch (kind_) {
        case TransferValueKind::nil:
            return true;
        case TransferValueKind::boolean:
            return *booleanIf() == *other.booleanIf();
        case TransferValueKind::number:
            return std::bit_cast<std::uint64_t>(*numberIf()) ==
                   std::bit_cast<std::uint64_t>(*other.numberIf());
        case TransferValueKind::string:
            return *stringIf() == *other.stringIf();
        case TransferValueKind::integer:
            return *integerIf() == *other.integerIf();
        case TransferValueKind::tagged_scalar:
            return *taggedScalarIf() == *other.taggedScalarIf();
        case TransferValueKind::buffer:
            return *bufferIf() == *other.bufferIf();
        case TransferValueKind::array:
            return children_ == other.children_;
        case TransferValueKind::object:
            return objectKeys_ == other.objectKeys_ && children_ == other.children_;
        }
        return false;
    }

private:
    using Scalar = std::variant<std::monostate, bool, double, std::string, std::int64_t, TaggedScalar, Buffer>;

    TransferValue(TransferValueKind kind, Scalar scalar) : kind_(kind), scalar_(std::move(scalar)) {}

    TransferValueKind kind_ = TransferValueKind::nil;
    Scalar scalar_;
    Array children_;
    std::vector<std::string> objectKeys_;
};

struct TransferValue::ObjectEntry {
    std::string key;
    TransferValue value;

    friend bool operator==(const ObjectEntry&, const ObjectEntry&) noexcept = default;
};

using TransferObjectEntry = TransferValue::ObjectEntry;

inline Result<TransferValue> TransferValue::object(std::vector<ObjectEntry> entries) {
    std::sort(entries.begin(), entries.end(), [](const ObjectEntry& left, const ObjectEntry& right) {
        return left.key < right.key;
    });
    for (std::size_t index = 1; index < entries.size(); ++index) {
        if (entries[index - 1].key == entries[index].key) {
            return std::unexpected(Error(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                         "TransferValue object keys must be unique"));
        }
    }

    TransferValue result;
    result.kind_ = TransferValueKind::object;
    result.objectKeys_.reserve(entries.size());
    result.children_.reserve(entries.size());
    for (ObjectEntry& entry : entries) {
        result.objectKeys_.push_back(std::move(entry.key));
        result.children_.push_back(std::move(entry.value));
    }
    return result;
}

struct TransferValueLimits {
    static constexpr std::uint64_t unlimited = std::numeric_limits<std::uint64_t>::max();

    std::uint64_t maxTotalBytes = 4 * 1024 * 1024;
    std::uint64_t maxNodes = 4096;
    std::uint32_t maxDepth = 32;
    std::uint64_t maxStringBytes = 1024 * 1024;
    std::uint64_t maxBufferBytes = 1024 * 1024;
    std::uint64_t maxArrayElements = 4096;
    std::uint64_t maxObjectEntries = 4096;
    std::uint64_t maxObjectKeyBytes = 1024;
};

struct TransferValueStats {
    std::uint64_t logicalBytes = 0;
    std::uint64_t nodes = 0;
    std::uint64_t stringBytes = 0;
    std::uint64_t bufferBytes = 0;
    std::uint64_t arrayElements = 0;
    std::uint64_t objectEntries = 0;
    std::uint32_t depth = 0;
};

namespace detail {

[[nodiscard]] inline Status transferLimitError(const char* message) {
    return std::unexpected(Error(ErrorCode::resource_limit, ErrorPhase::execution, message,
                                 StopReason::memory_limit));
}

[[nodiscard]] inline bool addWithin(std::uint64_t& destination, std::uint64_t units,
                                    std::uint64_t limit) noexcept {
    if (destination > limit || units > limit - destination) {
        return false;
    }
    destination += units;
    return true;
}

[[nodiscard]] inline Status validateTransferNode(const TransferValue& value, const TransferValueLimits& limits,
                                                 std::uint32_t depth, TransferValueStats& stats) {
    if (depth == 0 || depth > limits.maxDepth) {
        return transferLimitError("TransferValue depth limit exceeded");
    }
    if (!addWithin(stats.nodes, 1, limits.maxNodes)) {
        return transferLimitError("TransferValue node limit exceeded");
    }
    stats.depth = std::max(stats.depth, depth);

    constexpr std::uint64_t scalarBytes = 9;
    std::uint64_t ownBytes = 1;
    switch (value.kind()) {
    case TransferValueKind::nil:
        ownBytes = 1;
        break;
    case TransferValueKind::boolean:
        ownBytes = 2;
        break;
    case TransferValueKind::number:
    case TransferValueKind::integer:
        ownBytes = scalarBytes;
        break;
    case TransferValueKind::tagged_scalar:
        ownBytes = 17;
        break;
    case TransferValueKind::string: {
        const std::uint64_t bytes = static_cast<std::uint64_t>(value.stringIf()->size());
        if (bytes > limits.maxStringBytes || !addWithin(stats.stringBytes, bytes, limits.maxStringBytes)) {
            return transferLimitError("TransferValue string limit exceeded");
        }
        if (bytes > TransferValueLimits::unlimited - scalarBytes) {
            return transferLimitError("TransferValue byte size overflow");
        }
        ownBytes = scalarBytes + bytes;
        break;
    }
    case TransferValueKind::buffer: {
        const std::uint64_t bytes = static_cast<std::uint64_t>(value.bufferIf()->size());
        if (bytes > limits.maxBufferBytes || !addWithin(stats.bufferBytes, bytes, limits.maxBufferBytes)) {
            return transferLimitError("TransferValue buffer limit exceeded");
        }
        if (bytes > TransferValueLimits::unlimited - scalarBytes) {
            return transferLimitError("TransferValue byte size overflow");
        }
        ownBytes = scalarBytes + bytes;
        break;
    }
    case TransferValueKind::array: {
        const auto& values = *value.arrayIf();
        if (values.size() > limits.maxArrayElements ||
            !addWithin(stats.arrayElements, static_cast<std::uint64_t>(values.size()),
                       limits.maxArrayElements)) {
            return transferLimitError("TransferValue array element limit exceeded");
        }
        ownBytes = scalarBytes;
        break;
    }
    case TransferValueKind::object: {
        const std::span<const std::string> keys = value.objectKeys();
        const std::span<const TransferValue> values = value.objectValues();
        if (keys.size() != values.size()) {
            return std::unexpected(Error(ErrorCode::invalid_argument, ErrorPhase::execution,
                                         "TransferValue object storage is inconsistent"));
        }
        if (keys.size() > limits.maxObjectEntries ||
            !addWithin(stats.objectEntries, static_cast<std::uint64_t>(keys.size()),
                       limits.maxObjectEntries)) {
            return transferLimitError("TransferValue object entry limit exceeded");
        }
        ownBytes = scalarBytes;
        for (std::size_t index = 0; index < keys.size(); ++index) {
            const std::uint64_t keyBytes = static_cast<std::uint64_t>(keys[index].size());
            if (keyBytes > limits.maxObjectKeyBytes ||
                keyBytes > TransferValueLimits::unlimited - scalarBytes ||
                !addWithin(ownBytes, scalarBytes + keyBytes, limits.maxTotalBytes)) {
                return transferLimitError("TransferValue object key limit exceeded");
            }
            if (!addWithin(stats.stringBytes, keyBytes, limits.maxStringBytes)) {
                return transferLimitError("TransferValue string limit exceeded");
            }
            if (index != 0 && !(keys[index - 1] < keys[index])) {
                return std::unexpected(Error(ErrorCode::invalid_argument, ErrorPhase::execution,
                                             "TransferValue object keys are not canonical"));
            }
        }
        break;
    }
    }

    if (!addWithin(stats.logicalBytes, ownBytes, limits.maxTotalBytes)) {
        return transferLimitError("TransferValue total byte limit exceeded");
    }
    if (value.kind() == TransferValueKind::array) {
        for (const TransferValue& child : *value.arrayIf()) {
            if (auto status = validateTransferNode(child, limits, depth + 1, stats); !status) {
                return status;
            }
        }
    } else if (value.kind() == TransferValueKind::object) {
        for (const TransferValue& child : value.objectValues()) {
            if (auto status = validateTransferNode(child, limits, depth + 1, stats); !status) {
                return status;
            }
        }
    }
    return {};
}

} // namespace detail

[[nodiscard]] inline Result<TransferValueStats> validateTransferValue(
    const TransferValue& value, const TransferValueLimits& limits = {}) {
    TransferValueStats stats;
    if (auto status = detail::validateTransferNode(value, limits, 1, stats); !status) {
        return std::unexpected(std::move(status).error());
    }
    return stats;
}

[[nodiscard]] inline Result<TransferValueStats> validateTransferValues(
    std::span<const TransferValue> values, const TransferValueLimits& limits = {}) {
    TransferValueStats stats;
    for (const TransferValue& value : values) {
        if (auto status = detail::validateTransferNode(value, limits, 1, stats); !status) {
            return std::unexpected(std::move(status).error());
        }
    }
    return stats;
}

struct RpcAwait {
    std::string service;
    std::string method;
    TransferValue payload;

    friend bool operator==(const RpcAwait&, const RpcAwait&) noexcept = default;
};

struct RepositoryAwait {
    std::string repository;
    std::string operation;
    TransferValue payload;

    friend bool operator==(const RepositoryAwait&, const RepositoryAwait&) noexcept = default;
};

struct TimerAwait {
    std::uint64_t delayNanoseconds = 0;

    friend constexpr bool operator==(const TimerAwait&, const TimerAwait&) noexcept = default;
};

struct ActorMessageAwait {
    TaggedScalar recipient;
    std::string message;
    TransferValue payload;

    friend bool operator==(const ActorMessageAwait&, const ActorMessageAwait&) noexcept = default;
};

using AwaitRequest = std::variant<RpcAwait, RepositoryAwait, TimerAwait, ActorMessageAwait>;

enum class AwaitKind : std::uint8_t {
    rpc,
    repository,
    timer,
    actor_message,
    invalid,
};

[[nodiscard]] inline AwaitKind awaitKind(const AwaitRequest& request) noexcept {
    return request.valueless_by_exception() ? AwaitKind::invalid : static_cast<AwaitKind>(request.index());
}

struct AwaitRequestLimits {
    std::uint64_t maxRequestBytes = 4 * 1024 * 1024;
    std::uint64_t maxNameBytes = 1024;
    std::uint64_t maxTimerDelayNanoseconds = TransferValueLimits::unlimited;
    TransferValueLimits transferValue;
};

struct AwaitRequestStats {
    AwaitKind kind = AwaitKind::rpc;
    std::uint64_t logicalBytes = 0;
    TransferValueStats payload;
};

[[nodiscard]] inline Result<AwaitRequestStats> validateAwaitRequest(
    const AwaitRequest& request, const AwaitRequestLimits& limits = {}) {
    if (request.valueless_by_exception()) {
        return std::unexpected(Error(ErrorCode::invalid_argument, ErrorPhase::execution,
                                     "AwaitRequest has no active alternative"));
    }
    AwaitRequestStats stats;
    stats.kind = awaitKind(request);
    constexpr std::uint64_t headerBytes = 9;
    stats.logicalBytes = headerBytes;

    auto addName = [&](const std::string& name) -> Status {
        const std::uint64_t bytes = static_cast<std::uint64_t>(name.size());
        if (name.empty()) {
            return std::unexpected(Error(ErrorCode::invalid_argument, ErrorPhase::execution,
                                         "AwaitRequest names must not be empty"));
        }
        if (bytes > limits.maxNameBytes || bytes > TransferValueLimits::unlimited - headerBytes ||
            !detail::addWithin(stats.logicalBytes, headerBytes + bytes, limits.maxRequestBytes)) {
            return detail::transferLimitError("AwaitRequest name limit exceeded");
        }
        return {};
    };

    const TransferValue* payload = nullptr;
    if (const auto* rpc = std::get_if<RpcAwait>(&request)) {
        if (auto status = addName(rpc->service); !status) {
            return std::unexpected(std::move(status).error());
        }
        if (auto status = addName(rpc->method); !status) {
            return std::unexpected(std::move(status).error());
        }
        payload = &rpc->payload;
    } else if (const auto* repository = std::get_if<RepositoryAwait>(&request)) {
        if (auto status = addName(repository->repository); !status) {
            return std::unexpected(std::move(status).error());
        }
        if (auto status = addName(repository->operation); !status) {
            return std::unexpected(std::move(status).error());
        }
        payload = &repository->payload;
    } else if (const auto* timer = std::get_if<TimerAwait>(&request)) {
        if (timer->delayNanoseconds > limits.maxTimerDelayNanoseconds) {
            auto error = detail::transferLimitError("AwaitRequest timer delay limit exceeded");
            return std::unexpected(std::move(error).error());
        }
        if (!detail::addWithin(stats.logicalBytes, sizeof(timer->delayNanoseconds), limits.maxRequestBytes)) {
            auto error = detail::transferLimitError("AwaitRequest total byte limit exceeded");
            return std::unexpected(std::move(error).error());
        }
    } else if (const auto* actor = std::get_if<ActorMessageAwait>(&request)) {
        if (auto status = addName(actor->message); !status) {
            return std::unexpected(std::move(status).error());
        }
        if (!detail::addWithin(stats.logicalBytes, 17, limits.maxRequestBytes)) {
            auto error = detail::transferLimitError("AwaitRequest total byte limit exceeded");
            return std::unexpected(std::move(error).error());
        }
        payload = &actor->payload;
    }

    if (payload != nullptr) {
        auto validated = validateTransferValue(*payload, limits.transferValue);
        if (!validated) {
            return std::unexpected(std::move(validated).error());
        }
        stats.payload = *validated;
        if (!detail::addWithin(stats.logicalBytes, stats.payload.logicalBytes, limits.maxRequestBytes)) {
            auto error = detail::transferLimitError("AwaitRequest total byte limit exceeded");
            return std::unexpected(std::move(error).error());
        }
    }
    return stats;
}

} // namespace luax
