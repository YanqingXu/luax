#pragma once

#include <luax/Async.hpp>
#include <luax/Error.hpp>
#include <luax/MoveOnlyFunction.hpp>
#include <luax/Value.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace luax {

namespace detail {
class HostRetainedValueStore;
}

struct HostSuspend;

/** 表示由 Runtime 保持可达的单个不透明对象标识的显式惰性令牌。 */
class RetainedValueHandle {
public:
    RetainedValueHandle() noexcept = default;

    [[nodiscard]] bool valid() const noexcept {
        return runtimeIdentity_ != 0 && isolateGeneration_ != 0 && moduleGeneration_ != 0 && valueGeneration_ != 0;
    }

private:
    friend class Isolate;
    friend class detail::HostRetainedValueStore;

    RetainedValueHandle(std::uint64_t runtimeIdentity, std::uint32_t isolateSlot, std::uint32_t isolateGeneration,
                        std::uint32_t moduleSlot, std::uint32_t moduleGeneration, std::uint32_t valueSlot,
                        std::uint32_t valueGeneration) noexcept
        : runtimeIdentity_(runtimeIdentity), isolateSlot_(isolateSlot), isolateGeneration_(isolateGeneration),
          moduleSlot_(moduleSlot), moduleGeneration_(moduleGeneration), valueSlot_(valueSlot),
          valueGeneration_(valueGeneration) {}

    std::uint64_t runtimeIdentity_ = 0;
    std::uint32_t isolateSlot_ = 0;
    std::uint32_t isolateGeneration_ = 0;
    std::uint32_t moduleSlot_ = 0;
    std::uint32_t moduleGeneration_ = 0;
    std::uint32_t valueSlot_ = 0;
    std::uint32_t valueGeneration_ = 0;
};

enum class HostResourceKind : std::uint8_t {
    argument_bytes,
    result_bytes,
    copy_bytes,
    conversion_bytes,
    retained_bytes,
    effect_bytes,
    diagnostic_bytes,
};

struct HostBoundaryLimits {
    static constexpr std::uint64_t unlimited = std::numeric_limits<std::uint64_t>::max();

    std::uint64_t argumentBytes = 4 * 1024 * 1024;
    std::uint64_t resultBytes = 4 * 1024 * 1024;
    std::uint64_t copyBytes = 8 * 1024 * 1024;
    std::uint64_t conversionBytes = 8 * 1024 * 1024;
    std::uint64_t retainedBytes = 1024 * 1024;
    std::uint64_t effectBytes = 1024 * 1024;
    std::uint64_t diagnosticBytes = 64 * 1024;
    std::uint64_t descriptorBytes = 4 * 1024 * 1024;
};

/** 按调用统计的逻辑 Host 边界计量；所有计数器均饱和累加。 */
struct HostBoundarySnapshot {
    HostBoundaryLimits limits;
    std::uint64_t argumentBytes = 0;
    std::uint64_t resultBytes = 0;
    std::uint64_t copyBytes = 0;
    std::uint64_t conversionBytes = 0;
    std::uint64_t retainedBytes = 0;
    std::uint64_t effectBytes = 0;
    std::uint64_t diagnosticBytes = 0;
    std::uint64_t nativeWorkUnits = 0;
    std::uint64_t rejectedCharges = 0;
};

/** 在 ExecutionCell 轮次边界随 Isolate 指标采样的单调计数器。 */
struct HostBoundaryMetricsSnapshot {
    std::uint64_t argumentBytes = 0;
    std::uint64_t resultBytes = 0;
    std::uint64_t copyBytes = 0;
    std::uint64_t conversionBytes = 0;
    std::uint64_t retainedBytes = 0;
    std::uint64_t effectBytes = 0;
    std::uint64_t diagnosticBytes = 0;
    std::uint64_t nativeWorkUnits = 0;
    std::uint64_t descriptorBytes = 0;
    std::uint64_t descriptorPeakBytes = 0;
    std::uint64_t rejectedCharges = 0;
    std::uint64_t completedInvocations = 0;
    std::uint64_t retainedValueCount = 0;
    std::uint64_t retainedValuePeakCount = 0;
    std::uint64_t retainedValueBytes = 0;
    std::uint64_t retainedValuePeakBytes = 0;
    std::uint64_t retainedValueReleases = 0;
    std::uint64_t retainedValueRejections = 0;
    std::uint64_t logRecordsAccepted = 0;
    std::uint64_t logRecordsDropped = 0;
};

/** 所有 Host 边界交互共用的稳定逻辑表示。 */
struct HostValueMeasure {
    std::uint64_t valueBytes = 0;
    std::uint64_t payloadBytes = 0;
};

[[nodiscard]] constexpr HostValueMeasure measureHostValue(ValueKind kind, std::uint64_t payloadBytes = 0) noexcept {
    constexpr std::uint64_t scalarBytes = 9;
    switch (kind) {
    case ValueKind::nil:
        return {1, 0};
    case ValueKind::boolean:
        return {2, 0};
    case ValueKind::number:
    case ValueKind::integer:
        return {scalarBytes, 0};
    case ValueKind::tagged_scalar:
        return {17, 0};
    case ValueKind::object_handle:
        return {33, 0};
    case ValueKind::string:
    case ValueKind::buffer:
        return {payloadBytes > HostBoundaryLimits::unlimited - scalarBytes ? HostBoundaryLimits::unlimited
                                                                           : scalarBytes + payloadBytes,
                payloadBytes};
    }
    return {HostBoundaryLimits::unlimited, payloadBytes};
}

[[nodiscard]] inline HostValueMeasure measureHostValue(ValueView value) noexcept {
    switch (value.kind()) {
    case ValueKind::string:
        return measureHostValue(ValueKind::string, static_cast<std::uint64_t>(value.stringIf()->size()));
    case ValueKind::buffer:
        return measureHostValue(ValueKind::buffer, static_cast<std::uint64_t>(value.bufferIf()->size()));
    default:
        return measureHostValue(value.kind());
    }
}

enum class HostValueShapeKind : std::uint8_t {
    nil,
    boolean,
    number,
    string,
    integer,
    tagged_scalar,
    buffer,
    object_handle,
    dynamic,
};

struct HostValueShape {
    HostValueShapeKind kind = HostValueShapeKind::dynamic;
    TypeTag type;
    bool nullable = false;

    friend constexpr bool operator==(const HostValueShape&, const HostValueShape&) noexcept = default;
};

enum class HostFunctionResultMode : std::uint8_t {
    completed,
    structured_async,
};

struct HostFunctionSignature {
    std::vector<HostValueShape> arguments;
    std::vector<HostValueShape> results;
    HostFunctionResultMode resultMode = HostFunctionResultMode::completed;
};

/**
 * 注册后不可变；由 Bind 生成或由手写 HostFunction 提供。
 * 所有注册路径均要求 baseNativeWork 非零、结果模式已知、
 * 签名数量符合配置上限，且 TaggedScalar 类型已注册。
 * 直接注册和命名空间注册的名称必须为空或等于发布名称；
 * 类成员和 setter 的名称会替换为最终限定名称。
 */
struct HostFunctionDescriptor {
    std::string name;
    std::vector<HostFunctionSignature> signatures;
    std::uint64_t capability = 0;
    std::uint64_t baseNativeWork = 1;
    std::uint64_t compatibilityIdentity = 0;
};

enum class HostClassMemberKind : std::uint8_t {
    factory,
    method,
    readonly_field,
    property,
};

/** Host 命名空间表支持的两种不可变条目类型。 */
enum class HostNamespaceEntryKind : std::uint8_t {
    function,
    constant,
};

/** 由 Runtime 注册并发布到单个模块的不可变类权限描述。 */
struct HostClassDescriptor {
    std::string name;
    TypeTag type;
    std::uint32_t ownerShard = 0;
    std::uint32_t moduleEpoch = 0;
    std::uint64_t capability = 0;
    std::uint64_t compatibilityIdentity = 0;
};

namespace detail {
class HostFunctionAccess;
using HostTaggedScalarValidator = MoveOnlyFunction<bool(TypeTag, std::uint64_t) noexcept>;

class HostCallMeter {
public:
    [[nodiscard]] virtual Status charge(HostResourceKind kind, std::uint64_t units) noexcept = 0;
    [[nodiscard]] virtual Status consumeNativeWork(std::uint64_t units) noexcept = 0;
    [[nodiscard]] virtual Status suspend(HostSuspend suspension) noexcept = 0;
    [[nodiscard]] virtual HostBoundarySnapshot snapshot() const noexcept = 0;

protected:
    HostCallMeter() = default;
    virtual ~HostCallMeter() = default;
};

class HostRetainedValueStore {
public:
    [[nodiscard]] virtual Result<RetainedValueHandle> retain(std::uint32_t moduleSlot, std::uint32_t moduleGeneration,
                                                             const ObjectHandle& value) noexcept = 0;

protected:
    HostRetainedValueStore() = default;
    virtual ~HostRetainedValueStore() = default;

    [[nodiscard]] static RetainedValueHandle makeHandle(std::uint64_t runtimeIdentity, std::uint32_t isolateSlot,
                                                        std::uint32_t isolateGeneration, std::uint32_t moduleSlot,
                                                        std::uint32_t moduleGeneration, std::uint32_t valueSlot,
                                                        std::uint32_t valueGeneration) noexcept {
        return RetainedValueHandle(runtimeIdentity, isolateSlot, isolateGeneration, moduleSlot, moduleGeneration,
                                   valueSlot, valueGeneration);
    }
};
} // 命名空间 detail

enum class HostStepKind : std::uint8_t {
    completed,
    suspended,
};

struct HostReturn {
    std::vector<OwnedValue> values;
};

struct HostSuspend {
    AwaitRequest request;
    std::uint64_t retainedBytes = 0;
};

class HostStep {
public:
    [[nodiscard]] static HostStep completed(HostReturn returned) {
        return HostStep(std::move(returned));
    }

    [[nodiscard]] static HostStep completed(std::vector<OwnedValue> values = {}) {
        return completed(HostReturn{std::move(values)});
    }

    [[nodiscard]] static HostStep suspended(HostSuspend suspension) noexcept {
        return HostStep(std::move(suspension));
    }

    [[nodiscard]] HostStepKind kind() const noexcept {
        return kind_;
    }

    [[nodiscard]] std::span<const OwnedValue> values() const noexcept {
        return returned_.values;
    }

    [[nodiscard]] const HostSuspend* suspensionIf() const noexcept {
        return kind_ == HostStepKind::suspended ? &suspension_ : nullptr;
    }

    [[nodiscard]] HostSuspend* suspensionIf() noexcept {
        return kind_ == HostStepKind::suspended ? &suspension_ : nullptr;
    }

private:
    explicit HostStep(HostReturn returned) : returned_(std::move(returned)) {}
    explicit HostStep(HostSuspend suspension) noexcept
        : kind_(HostStepKind::suspended), suspension_(std::move(suspension)) {}

    HostStepKind kind_ = HostStepKind::completed;
    HostReturn returned_;
    HostSuspend suspension_;
};

class HostCallContext {
public:
    HostCallContext(const HostCallContext&) = delete;
    HostCallContext& operator=(const HostCallContext&) = delete;
    HostCallContext(HostCallContext&&) = delete;
    HostCallContext& operator=(HostCallContext&&) = delete;

    [[nodiscard]] std::string_view functionName() const noexcept {
        return functionName_;
    }

    [[nodiscard]] std::size_t argumentCount() const noexcept {
        return argumentCount_;
    }

    [[nodiscard]] std::size_t maxArguments() const noexcept {
        return maxArguments_;
    }

    [[nodiscard]] std::size_t maxArgumentStringBytes() const noexcept {
        return maxArgumentStringBytes_;
    }

    [[nodiscard]] std::size_t maxArgumentBufferBytes() const noexcept {
        return maxArgumentBufferBytes_;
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

    [[nodiscard]] bool acceptsTaggedScalar(TypeTag type, std::uint64_t bits) const noexcept {
        return taggedScalarValidator_ && taggedScalarValidator_(type, bits);
    }

    [[nodiscard]] const HostFunctionDescriptor& descriptor() const noexcept {
        return descriptor_;
    }

    [[nodiscard]] Status consumeNativeWork(std::uint64_t units = 1) const noexcept {
        return meter_.consumeNativeWork(units);
    }

    [[nodiscard]] Status consumeConversionBytes(std::uint64_t bytes) const noexcept {
        return meter_.charge(HostResourceKind::conversion_bytes, bytes);
    }

    [[nodiscard]] Status reserveRetainedBytes(std::uint64_t bytes) const noexcept {
        return meter_.charge(HostResourceKind::retained_bytes, bytes);
    }

    [[nodiscard]] Result<RetainedValueHandle> retainObject(ValueView value) const noexcept {
        const ObjectHandle* handle = value.objectHandleIf();
        if (handle == nullptr) {
            return std::unexpected(Error(ErrorCode::unsupported_value, ErrorPhase::execution,
                                         "Host retention accepts only an opaque object handle"));
        }
        if (!handle->structurallyValid()) {
            return std::unexpected(Error(ErrorCode::stale_handle, ErrorPhase::execution,
                                         "Host retention rejected a structurally stale object handle"));
        }
        if (retainedValueStore_ == nullptr) {
            return std::unexpected(
                Error(ErrorCode::invalid_state, ErrorPhase::execution, "Host retention authority is unavailable"));
        }
        if (auto status = reserveRetainedBytes(measureHostValue(ValueKind::object_handle).valueBytes); !status) {
            return std::unexpected(std::move(status).error());
        }
        return retainedValueStore_->retain(moduleSlot_, moduleGeneration_, *handle);
    }

    [[nodiscard]] Status consumeEffectBytes(std::uint64_t bytes) const noexcept {
        return meter_.charge(HostResourceKind::effect_bytes, bytes);
    }

    [[nodiscard]] Status consumeDiagnosticBytes(std::uint64_t bytes) const noexcept {
        return meter_.charge(HostResourceKind::diagnostic_bytes, bytes);
    }

    [[nodiscard]] HostBoundarySnapshot boundarySnapshot() const noexcept {
        return meter_.snapshot();
    }

private:
    friend class detail::HostFunctionAccess;

    HostCallContext(std::string_view functionName, std::size_t argumentCount, std::size_t maxArguments,
                    std::size_t maxArgumentStringBytes, std::size_t maxArgumentBufferBytes, std::size_t maxResults,
                    std::size_t maxResultStringBytes, std::size_t maxResultBufferBytes, std::size_t maxDiagnosticBytes,
                    const HostFunctionDescriptor& descriptor, detail::HostTaggedScalarValidator& taggedScalarValidator,
                    detail::HostCallMeter& meter, detail::HostRetainedValueStore* retainedValueStore,
                    std::uint32_t moduleSlot, std::uint32_t moduleGeneration) noexcept
        : functionName_(functionName), argumentCount_(argumentCount), maxArguments_(maxArguments),
          maxArgumentStringBytes_(maxArgumentStringBytes), maxArgumentBufferBytes_(maxArgumentBufferBytes),
          maxResults_(maxResults), maxResultStringBytes_(maxResultStringBytes),
          maxResultBufferBytes_(maxResultBufferBytes), maxDiagnosticBytes_(maxDiagnosticBytes), descriptor_(descriptor),
          taggedScalarValidator_(taggedScalarValidator), meter_(meter), retainedValueStore_(retainedValueStore),
          moduleSlot_(moduleSlot), moduleGeneration_(moduleGeneration) {}

    std::string_view functionName_;
    std::size_t argumentCount_;
    std::size_t maxArguments_;
    std::size_t maxArgumentStringBytes_;
    std::size_t maxArgumentBufferBytes_;
    std::size_t maxResults_;
    std::size_t maxResultStringBytes_;
    std::size_t maxResultBufferBytes_;
    std::size_t maxDiagnosticBytes_;
    const HostFunctionDescriptor& descriptor_;
    detail::HostTaggedScalarValidator& taggedScalarValidator_;
    detail::HostCallMeter& meter_;
    detail::HostRetainedValueStore* retainedValueStore_;
    std::uint32_t moduleSlot_;
    std::uint32_t moduleGeneration_;
};

class HostFunction {
public:
    using Callback = MoveOnlyFunction<Result<HostStep>(HostCallContext&, std::span<const ValueView>)>;

    HostFunction() noexcept = default;

    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, HostFunction> &&
                 std::same_as<std::invoke_result_t<Function&, HostCallContext&, std::span<const ValueView>>,
                              Result<HostStep>>)
    HostFunction(Function&& function) : callback_(std::forward<Function>(function)) {}

    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, HostFunction> &&
                 std::same_as<std::invoke_result_t<Function&, HostCallContext&, std::span<const ValueView>>,
                              Result<HostStep>>)
    HostFunction(HostFunctionDescriptor descriptor, Function&& function)
        : callback_(std::forward<Function>(function)), descriptor_(std::move(descriptor)) {}

    HostFunction(const HostFunction&) = delete;
    HostFunction& operator=(const HostFunction&) = delete;
    HostFunction(HostFunction&&) noexcept = default;
    HostFunction& operator=(HostFunction&&) noexcept = default;
    ~HostFunction() noexcept {
        const bool guarded = static_cast<bool>(activityHook_);
        if (guarded) {
            try {
                activityHook_(true);
            } catch (...) {
                std::terminate();
            }
        }

        callback_ = nullptr;

        if (guarded) {
            try {
                activityHook_(false);
            } catch (...) {
                std::terminate();
            }
        }
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(callback_);
    }

    [[nodiscard]] const HostFunctionDescriptor& descriptor() const noexcept {
        return descriptor_;
    }

private:
    friend class detail::HostFunctionAccess;

    using ActivityHook = MoveOnlyFunction<void(bool)>;
    using TaggedScalarValidator = detail::HostTaggedScalarValidator;

    struct Limits {
        std::size_t maxArguments = 0;
        std::size_t maxArgumentStringBytes = 0;
        std::size_t maxArgumentBufferBytes = 0;
        std::size_t maxResults = 0;
        std::size_t maxResultStringBytes = 0;
        std::size_t maxResultBufferBytes = 0;
        std::size_t maxDiagnosticBytes = 0;
    };

    Callback callback_;
    ActivityHook activityHook_;
    TaggedScalarValidator taggedScalarValidator_;
    HostFunctionDescriptor descriptor_;
    Limits limits_;
    detail::HostRetainedValueStore* retainedValueStore_ = nullptr;
    std::uint32_t moduleSlot_ = 0;
    std::uint32_t moduleGeneration_ = 0;
};

/** 单个类成员，转换到与普通 Bind 调用相同的 HostFunction 边界。 */
class HostClassMember {
public:
    HostClassMember() noexcept = default;

    HostClassMember(std::string name, HostClassMemberKind kind, HostFunction function, HostFunction setter = {})
        : name_(std::move(name)), kind_(kind), function_(std::move(function)), setter_(std::move(setter)) {}

    HostClassMember(const HostClassMember&) = delete;
    HostClassMember& operator=(const HostClassMember&) = delete;
    HostClassMember(HostClassMember&&) noexcept = default;
    HostClassMember& operator=(HostClassMember&&) noexcept = default;

    [[nodiscard]] std::string_view name() const noexcept {
        return name_;
    }

    [[nodiscard]] HostClassMemberKind kind() const noexcept {
        return kind_;
    }

    [[nodiscard]] const HostFunction& function() const noexcept {
        return function_;
    }

    [[nodiscard]] const HostFunction& setter() const noexcept {
        return setter_;
    }

private:
    friend class detail::HostFunctionAccess;

    std::string name_;
    HostClassMemberKind kind_ = HostClassMemberKind::method;
    HostFunction function_;
    HostFunction setter_;
};

/** 由 bind::ClassBuilder 生成或手动组装的仅可移动注册产物。 */
class HostClass {
public:
    HostClass() noexcept = default;
    explicit HostClass(HostClassDescriptor descriptor) : descriptor_(std::move(descriptor)) {}

    HostClass(const HostClass&) = delete;
    HostClass& operator=(const HostClass&) = delete;
    HostClass(HostClass&&) noexcept = default;
    HostClass& operator=(HostClass&&) noexcept = default;

    [[nodiscard]] const HostClassDescriptor& descriptor() const noexcept {
        return descriptor_;
    }

    [[nodiscard]] std::span<const HostClassMember> members() const noexcept {
        return members_;
    }

    void add(HostClassMember member) {
        members_.push_back(std::move(member));
    }

private:
    friend class detail::HostFunctionAccess;

    HostClassDescriptor descriptor_;
    std::vector<HostClassMember> members_;
};

/** 只读 Host 命名空间中的单个条目。 */
class HostNamespaceEntry {
public:
    [[nodiscard]] static HostNamespaceEntry function(std::string name, HostFunction function) {
        return HostNamespaceEntry(std::move(name), std::move(function));
    }

    [[nodiscard]] static HostNamespaceEntry constant(std::string name, OwnedValue value) {
        return HostNamespaceEntry(std::move(name), std::move(value));
    }

    HostNamespaceEntry(const HostNamespaceEntry&) = delete;
    HostNamespaceEntry& operator=(const HostNamespaceEntry&) = delete;
    HostNamespaceEntry(HostNamespaceEntry&&) noexcept = default;
    HostNamespaceEntry& operator=(HostNamespaceEntry&&) noexcept = default;

    [[nodiscard]] std::string_view name() const noexcept {
        return name_;
    }
    [[nodiscard]] HostNamespaceEntryKind kind() const noexcept {
        return kind_;
    }
    [[nodiscard]] const HostFunction& hostFunction() const noexcept {
        return function_;
    }
    [[nodiscard]] const OwnedValue& value() const noexcept {
        return value_;
    }

private:
    friend class detail::HostFunctionAccess;

    HostNamespaceEntry(std::string name, HostFunction function)
        : name_(std::move(name)), kind_(HostNamespaceEntryKind::function), function_(std::move(function)) {}
    HostNamespaceEntry(std::string name, OwnedValue value)
        : name_(std::move(name)), kind_(HostNamespaceEntryKind::constant), value_(std::move(value)) {}

    std::string name_;
    HostNamespaceEntryKind kind_ = HostNamespaceEntryKind::constant;
    HostFunction function_;
    OwnedValue value_;
};

/** 仅可移动、以事务方式发布的只读命名空间，包含 Host 函数和标量常量。 */
class HostNamespace {
public:
    explicit HostNamespace(std::string name) : name_(std::move(name)) {}

    HostNamespace(const HostNamespace&) = delete;
    HostNamespace& operator=(const HostNamespace&) = delete;
    HostNamespace(HostNamespace&&) noexcept = default;
    HostNamespace& operator=(HostNamespace&&) noexcept = default;

    [[nodiscard]] std::string_view name() const noexcept {
        return name_;
    }
    [[nodiscard]] std::span<const HostNamespaceEntry> entries() const noexcept {
        return entries_;
    }
    void add(HostNamespaceEntry entry) {
        entries_.push_back(std::move(entry));
    }

private:
    friend class detail::HostFunctionAccess;

    std::string name_;
    std::vector<HostNamespaceEntry> entries_;
};

} // 命名空间 luax
