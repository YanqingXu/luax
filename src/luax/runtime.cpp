#include <luax/Runtime.hpp>

#include "common/lua_error.hpp"
#include "compiler/codegen/codegen.hpp"
#include "compiler/parser/parser.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/upvalue.hpp"
#include "core/value.hpp"
#include "luax/host_internal.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"
#include "stdlib/standard_library.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm_constants.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace luax::detail {

namespace {

std::atomic<std::uint64_t> nextRuntimeIdentity{1};
constexpr std::size_t fallbackDiagnosticBytes = 4096;

class RuntimeIdentityExhausted final : public std::runtime_error {
public:
    RuntimeIdentityExhausted() : std::runtime_error("Luax runtime identity space is exhausted") {}
};

[[nodiscard]] ErrorCode errorCodeForRuntimeFault(Lua::RuntimeFaultKind kind) noexcept {
    switch (kind) {
    case Lua::RuntimeFaultKind::Runtime:
        return ErrorCode::runtime_error;
    case Lua::RuntimeFaultKind::IntegerOverflow:
        return ErrorCode::integer_overflow;
    case Lua::RuntimeFaultKind::PrecisionLoss:
        return ErrorCode::precision_loss;
    case Lua::RuntimeFaultKind::DivisionByZero:
        return ErrorCode::division_by_zero;
    }
    return ErrorCode::runtime_error;
}

[[nodiscard]] std::uint64_t allocateRuntimeIdentity() noexcept {
    std::uint64_t current = nextRuntimeIdentity.load(std::memory_order_relaxed);
    while (current != 0) {
        const std::uint64_t next = current == std::numeric_limits<std::uint64_t>::max() ? 0 : current + 1;
        if (nextRuntimeIdentity.compare_exchange_weak(current, next, std::memory_order_relaxed)) {
            return current;
        }
    }
    return 0;
}

[[nodiscard]] std::uint32_t nextGeneration(std::uint32_t generation) noexcept {
    if (generation == std::numeric_limits<std::uint32_t>::max()) {
        return 0;
    }
    return generation + 1;
}

[[nodiscard]] std::string boundedMessage(std::string_view message, std::size_t limit) {
    if (message.size() <= limit) {
        return std::string(message);
    }
    return std::string(message.substr(0, limit));
}

[[nodiscard]] Error makeError(ErrorCode code, ErrorPhase phase, std::string message,
                              StopReason stopReason = StopReason::none) {
    return Error(code, phase, std::move(message), stopReason);
}

[[nodiscard]] Error wrongThreadError() {
    return makeError(ErrorCode::wrong_thread, ErrorPhase::lifecycle,
                     "Luax runtime operation must execute on its owner thread");
}

[[nodiscard]] Error staleIsolateError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::lifecycle,
                     "Luax isolate handle is closed, foreign, or stale");
}

[[nodiscard]] Error staleModuleError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::loading, "Luax module handle is unloaded, foreign, or stale");
}

[[nodiscard]] Error staleFunctionError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                     "Luax function handle is unloaded, foreign, or stale");
}

[[nodiscard]] Error hostReentrancyError(ErrorPhase phase) {
    return makeError(ErrorCode::invalid_state, phase,
                     "Luax runtime operations cannot re-enter the VM from a HostFunction callback");
}

struct ModuleSlot {
    std::uint32_t generation = 1;
    Lua::Function* initializer = nullptr;
    Lua::Table* environment = nullptr;

    struct FunctionSlot {
        std::uint32_t generation = 1;
        Lua::Function* function = nullptr;
    };

    std::vector<FunctionSlot> functions;
};

class IsolateState {
public:
    explicit IsolateState(const RuntimeConfig& config)
        : context(nullptr, nullptr, makeRuntimeConfiguration(config)), state(Lua::LuaState::create(context)) {}

    IsolateState(const IsolateState&) = delete;
    IsolateState& operator=(const IsolateState&) = delete;

    void clear() noexcept {
        if (state) {
            state->setTop(0);
        }
        for (ModuleSlot& module : modules) {
            if (module.initializer != nullptr) {
                for (ModuleSlot::FunctionSlot& function : module.functions) {
                    if (function.function != nullptr) {
                        context.gc().removeRoot(function.function);
                        function.function = nullptr;
                        function.generation = nextGeneration(function.generation);
                    }
                }
                context.gc().removeRoot(module.initializer);
                module.initializer = nullptr;
                module.environment = nullptr;
                module.generation = nextGeneration(module.generation);
            }
        }
        state.reset();
    }

    ~IsolateState() noexcept {
        clear();
    }

    Lua::EngineContext context;
    Lua::UPtr<Lua::LuaState> state;
    std::vector<ModuleSlot> modules;

private:
    static Lua::RuntimeConfiguration makeRuntimeConfiguration(const RuntimeConfig& config) {
        Lua::RuntimeConfiguration result;
        result.languageProfile = config.languageProfile == LanguageProfile::yan_game_strict_v1
                                     ? Lua::LanguageProfile::YanGameStrictV1
                                     : Lua::LanguageProfile::Lua51CompatV1;
        result.compilation.maxSourceBytes = config.maxSourceBytes;
        return result;
    }
};

struct IsolateSlot {
    std::uint32_t generation = 1;
    std::unique_ptr<IsolateState> state;
};

} // namespace

class RuntimeImpl {
public:
    RuntimeImpl(RuntimeConfig value, std::uint64_t identityValue) : config(std::move(value)), identity(identityValue) {
        std::ranges::sort(config.taggedScalarTypes, {},
                          [](const TaggedScalarType& entry) { return std::pair{entry.type.id, entry.type.version}; });
    }

    void shutdownNow() noexcept {
        if (stopped) {
            return;
        }
        for (IsolateSlot& isolate : isolates) {
            if (isolate.state) {
                isolate.state->clear();
                isolate.state.reset();
                isolate.generation = nextGeneration(isolate.generation);
            }
        }
        stopped = true;
    }

    ~RuntimeImpl() noexcept {
        shutdownNow();
    }

    RuntimeConfig config;
    std::uint64_t identity;
    bool stopped = false;
    std::vector<IsolateSlot> isolates;
};

namespace {

struct StackReset {
    Lua::LuaState* state;

    ~StackReset() noexcept {
        state->setTop(0);
    }
};

[[nodiscard]] std::optional<Error> validateConfig(const RuntimeConfig& config) {
    constexpr std::size_t maxIsolates = 65536;
    constexpr std::size_t maxModules = 1024 * 1024;
    constexpr std::size_t maxFunctions = 1024 * 1024;
    constexpr std::size_t maxSourceBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxChunkNameBytes = 64 * 1024;
    constexpr std::size_t maxExportNameBytes = 64 * 1024;
    constexpr std::size_t maxArguments = 4096;
    constexpr std::size_t maxArgumentStringBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxResults = 4096;
    constexpr std::size_t maxResultStringBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxDiagnosticBytes = 64 * 1024;
    constexpr std::size_t maxTaggedScalarTypes = 4096;
    constexpr std::size_t maxTaggedScalarTypeNameBytes = 1024;
    constexpr std::size_t maxTaggedScalarTypeNameTotalBytes = 1024 * 1024;

    if (config.languageProfile != LanguageProfile::lua51_compat_v1 &&
        config.languageProfile != LanguageProfile::yan_game_strict_v1) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig contains an unknown language profile");
    }

    if (config.maxIsolates == 0 || config.maxIsolates > maxIsolates || config.maxModulesPerIsolate == 0 ||
        config.maxModulesPerIsolate > maxModules || config.maxFunctionsPerModule == 0 ||
        config.maxFunctionsPerModule > maxFunctions || config.maxSourceBytes == 0 ||
        config.maxSourceBytes > maxSourceBytes || config.maxChunkNameBytes == 0 ||
        config.maxChunkNameBytes > maxChunkNameBytes || config.maxExportNameBytes == 0 ||
        config.maxExportNameBytes > maxExportNameBytes || config.maxArguments == 0 ||
        config.maxArguments > maxArguments || config.maxArgumentStringBytes == 0 ||
        config.maxArgumentStringBytes > maxArgumentStringBytes || config.maxResults == 0 ||
        config.maxResults > maxResults || config.maxResultStringBytes == 0 ||
        config.maxResultStringBytes > maxResultStringBytes || config.maxDiagnosticBytes == 0 ||
        config.maxDiagnosticBytes > maxDiagnosticBytes || config.maxTaggedScalarTypes == 0 ||
        config.maxTaggedScalarTypes > maxTaggedScalarTypes || config.maxTaggedScalarTypeNameBytes == 0 ||
        config.maxTaggedScalarTypeNameBytes > maxTaggedScalarTypeNameBytes ||
        config.maxTaggedScalarTypeNameTotalBytes == 0 ||
        config.maxTaggedScalarTypeNameTotalBytes > maxTaggedScalarTypeNameTotalBytes) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig contains a zero or unsupported bound");
    }

    if (config.taggedScalarTypes.size() > config.maxTaggedScalarTypes) {
        return makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                         "RuntimeConfig TaggedScalar type registry exceeds its entry limit");
    }

    const auto validTypeName = [](std::string_view name) {
        const auto asciiLetter = [](char value) {
            return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
        };
        const auto asciiDigit = [](char value) { return value >= '0' && value <= '9'; };
        if (name.empty() || !asciiLetter(name.front())) {
            return false;
        }
        return std::ranges::all_of(
            name, [&](char value) { return asciiLetter(value) || asciiDigit(value) || value == '_' || value == '.'; });
    };

    std::size_t typeNameBytes = 0;
    for (std::size_t index = 0; index < config.taggedScalarTypes.size(); ++index) {
        const TaggedScalarType& entry = config.taggedScalarTypes[index];
        if (entry.type.id == 0 || entry.type.version == 0) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type tags must have non-zero id and version");
        }
        if (entry.bitWidth == 0 || entry.bitWidth > 64) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar bit width must be in [1, 64]");
        }
        if (entry.name.size() > config.maxTaggedScalarTypeNameBytes || !validTypeName(entry.name)) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type name is invalid or exceeds its byte limit");
        }
        if (entry.name.size() > config.maxTaggedScalarTypeNameTotalBytes - typeNameBytes) {
            return makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type names exceed their total byte limit");
        }
        typeNameBytes += entry.name.size();
        for (std::size_t previous = 0; previous < index; ++previous) {
            const TaggedScalarType& existing = config.taggedScalarTypes[previous];
            if (entry.type == existing.type) {
                return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                 "RuntimeConfig TaggedScalar type tags must be unique");
            }
            if (entry.name == existing.name) {
                return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                 "RuntimeConfig TaggedScalar type names must be unique");
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] const TaggedScalarType* findRegisteredTaggedScalar(const RuntimeConfig& config, TypeTag type) noexcept {
    const auto found = std::ranges::find(config.taggedScalarTypes, type, &TaggedScalarType::type);
    return found == config.taggedScalarTypes.end() ? nullptr : std::addressof(*found);
}

[[nodiscard]] bool fitsTaggedScalarWidth(const TaggedScalarType& type, std::uint64_t bits) noexcept {
    return type.bitWidth == 64 || bits < (std::uint64_t{1} << type.bitWidth);
}

[[nodiscard]] IsolateSlot* findIsolate(RuntimeImpl& runtime, std::uint64_t runtimeIdentity, std::uint32_t slot,
                                       std::uint32_t generation) noexcept {
    if (runtime.identity != runtimeIdentity || slot >= runtime.isolates.size()) {
        return nullptr;
    }
    IsolateSlot& isolate = runtime.isolates[slot];
    if (!isolate.state || isolate.generation != generation) {
        return nullptr;
    }
    return &isolate;
}

[[nodiscard]] ModuleSlot* findModule(IsolateState& isolate, std::uint32_t slot, std::uint32_t generation) noexcept {
    if (slot >= isolate.modules.size()) {
        return nullptr;
    }
    ModuleSlot& module = isolate.modules[slot];
    if (module.initializer == nullptr || module.generation != generation) {
        return nullptr;
    }
    return &module;
}

[[nodiscard]] ModuleSlot::FunctionSlot* findFunction(ModuleSlot& module, std::uint32_t slot,
                                                     std::uint32_t generation) noexcept {
    if (slot >= module.functions.size()) {
        return nullptr;
    }
    ModuleSlot::FunctionSlot& function = module.functions[slot];
    if (function.function == nullptr || function.generation != generation) {
        return nullptr;
    }
    return &function;
}

[[nodiscard]] std::string runtimeErrorMessage(Lua::LuaState& state, std::size_t limit) {
    if (state.getTop() < 1) {
        return "Luax execution failed";
    }
    const Lua::Value& value = state.at(-1);
    if (!value.isString() || value.asString() == nullptr) {
        return "Luax execution failed with a non-string error object";
    }
    return boundedMessage(value.asString()->view(), limit);
}

[[nodiscard]] Result<OwnedValue> detachValue(const Lua::Value& value, std::size_t& stringBytes,
                                             const RuntimeConfig& config) {
    if (value.isNil()) {
        return OwnedValue::nil();
    }
    if (value.isBoolean()) {
        return OwnedValue::boolean(value.asBoolean());
    }
    if (value.isNumber()) {
        return OwnedValue::number(value.asNumber());
    }
    if (value.isInteger()) {
        return OwnedValue::integer(value.asInteger());
    }
    if (value.isTaggedScalar()) {
        const Lua::TaggedScalar scalar = value.asTaggedScalar();
        const TypeTag type{scalar.type.id, scalar.type.version};
        const TaggedScalarType* registered = findRegisteredTaggedScalar(config, type);
        if (registered == nullptr || !fitsTaggedScalarWidth(*registered, scalar.bits)) {
            return std::unexpected(makeError(ErrorCode::unsupported_value, ErrorPhase::execution,
                                             "Luax cannot detach an unregistered or out-of-width TaggedScalar result"));
        }
        return OwnedValue::taggedScalar(type, scalar.bits);
    }
    if (value.isString() && value.asString() != nullptr) {
        const std::string_view data = value.asString()->view();
        if (data.size() > config.maxResultStringBytes - stringBytes) {
            return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                             "Luax result string budget exceeded", StopReason::memory_limit));
        }
        stringBytes += data.size();
        return OwnedValue::string(std::string(data));
    }
    return std::unexpected(
        makeError(ErrorCode::unsupported_value, ErrorPhase::execution,
                  "Luax can detach only nil, boolean, integer, number, string, and registered TaggedScalar results"));
}

[[nodiscard]] Result<CallResult> executeFunction(IsolateState& isolate, Lua::Function* function,
                                                 std::span<const ValueView> arguments, const RuntimeConfig& config) {
    if (arguments.size() > config.maxArguments) {
        return std::unexpected(
            makeError(ErrorCode::resource_limit, ErrorPhase::execution, "Luax argument count limit exceeded"));
    }

    isolate.state->setTop(0);
    StackReset reset{isolate.state.get()};
    isolate.state->pushFunction(function);

    std::size_t argumentStringBytes = 0;
    for (const ValueView argument : arguments) {
        switch (argument.kind()) {
        case ValueKind::nil:
            isolate.state->pushValue(Lua::Value());
            break;
        case ValueKind::boolean:
            isolate.state->pushBoolean(*argument.booleanIf());
            break;
        case ValueKind::number:
            isolate.state->pushNumber(*argument.numberIf());
            break;
        case ValueKind::integer:
            isolate.state->pushValue(Lua::Value(static_cast<Lua::LuaInteger>(*argument.integerIf())));
            break;
        case ValueKind::tagged_scalar: {
            const TaggedScalar& value = *argument.taggedScalarIf();
            const TaggedScalarType* registered = findRegisteredTaggedScalar(config, value.type);
            if (registered == nullptr || !fitsTaggedScalarWidth(*registered, value.bits)) {
                return std::unexpected(makeError(ErrorCode::invalid_argument, ErrorPhase::execution,
                                                 "Luax TaggedScalar argument type is unregistered or out of width"));
            }
            isolate.state->pushValue(
                Lua::Value(Lua::TaggedScalar{Lua::TypeTag{value.type.id, value.type.version}, value.bits}));
            break;
        }
        case ValueKind::string: {
            const std::string& value = *argument.stringIf();
            if (value.size() > config.maxArgumentStringBytes - argumentStringBytes) {
                return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax argument string budget exceeded", StopReason::memory_limit));
            }
            argumentStringBytes += value.size();
            isolate.state->pushString(isolate.context.strings().intern(value));
            break;
        }
        }
    }

    const Lua::i32 status = isolate.state->pcall(static_cast<Lua::i32>(arguments.size()), Lua::MULTRET, 0);
    if (status != Lua::LUA_OK) {
        if (std::optional<Error> hostError = isolate.state->takeLastHostError()) {
            return std::unexpected(std::move(*hostError));
        }
        const StopReason stopReason = status == Lua::LUA_ERRMEM ? StopReason::memory_limit : StopReason::runtime_fault;
        const ErrorCode code = status == Lua::LUA_ERRMEM
                                   ? ErrorCode::resource_limit
                                   : errorCodeForRuntimeFault(isolate.state->getLastRuntimeFaultKind());
        return std::unexpected(Error(code, ErrorPhase::execution,
                                     runtimeErrorMessage(*isolate.state, config.maxDiagnosticBytes), stopReason));
    }

    const Lua::i32 resultCount = isolate.state->getTop();
    if (resultCount < 0 || static_cast<std::size_t>(resultCount) > config.maxResults) {
        return std::unexpected(
            makeError(ErrorCode::resource_limit, ErrorPhase::execution, "Luax result count limit exceeded"));
    }

    CallResult result;
    result.values.reserve(static_cast<std::size_t>(resultCount));
    std::size_t resultStringBytes = 0;
    for (Lua::i32 index = 1; index <= resultCount; ++index) {
        auto detached = detachValue(isolate.state->at(index), resultStringBytes, config);
        if (!detached) {
            return std::unexpected(std::move(detached.error()));
        }
        result.values.push_back(std::move(*detached));
    }
    return result;
}

} // namespace

struct RuntimeControl {
    std::mutex mutex;
    std::thread::id owner;
    RuntimeImpl* runtime = nullptr;
    std::uint64_t identity = 0;
    bool hostCallbackActive = false;
};

} // namespace luax::detail

namespace luax {

Runtime::Runtime(RuntimeConfig config) {
    const std::uint64_t identity = detail::allocateRuntimeIdentity();
    if (identity == 0) {
        throw detail::RuntimeIdentityExhausted();
    }

    control_ = std::make_shared<detail::RuntimeControl>();
    control_->owner = std::this_thread::get_id();
    control_->identity = identity;
    impl_ = std::make_unique<detail::RuntimeImpl>(std::move(config), identity);
    control_->runtime = impl_.get();
}

Result<std::unique_ptr<Runtime>> Runtime::create(RuntimeConfig config) noexcept {
    const std::size_t diagnosticLimit =
        config.maxDiagnosticBytes == 0 ? detail::fallbackDiagnosticBytes : config.maxDiagnosticBytes;
    try {
        if (auto error = detail::validateConfig(config)) {
            return std::unexpected(std::move(*error));
        }
        return std::unique_ptr<Runtime>(new Runtime(std::move(config)));
    } catch (const detail::RuntimeIdentityExhausted& error) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                                                 "Luax runtime allocation failed", StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::configuration,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::configuration,
                                                 "Unknown Luax runtime construction failure",
                                                 StopReason::runtime_fault));
    }
}

Runtime::~Runtime() noexcept {
    if (!control_) {
        return;
    }
    if (std::this_thread::get_id() != control_->owner) {
        std::terminate();
    }
    if (control_->hostCallbackActive) {
        std::terminate();
    }

    {
        std::scoped_lock lock(control_->mutex);
        if (impl_) {
            impl_->shutdownNow();
        }
        control_->runtime = nullptr;
        impl_.reset();
    }
    control_.reset();
}

Result<Isolate> Runtime::createIsolate() noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_ || std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        if (!impl_ || control_->runtime != impl_.get() || impl_->stopped) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::lifecycle, "Luax runtime is shut down"));
        }
        diagnosticLimit = impl_->config.maxDiagnosticBytes;

        std::size_t slot = impl_->isolates.size();
        for (std::size_t index = 0; index < impl_->isolates.size(); ++index) {
            if (!impl_->isolates[index].state && impl_->isolates[index].generation != 0) {
                slot = index;
                break;
            }
        }
        if (slot == impl_->isolates.size()) {
            if (impl_->isolates.size() >= impl_->config.maxIsolates) {
                return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::lifecycle,
                                                         "Luax isolate capacity exceeded"));
            }
            impl_->isolates.emplace_back();
        }

        detail::IsolateSlot& isolate = impl_->isolates[slot];
        isolate.state = std::make_unique<detail::IsolateState>(impl_->config);
        return Isolate(control_, impl_->identity, static_cast<std::uint32_t>(slot), isolate.generation);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::lifecycle,
                                                 "Luax isolate allocation failed", StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax isolate construction failure",
                                                 StopReason::runtime_fault));
    }
}

Status Runtime::shutdown() noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_ || std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        if (!impl_ || control_->runtime != impl_.get()) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::lifecycle, "Luax runtime is unavailable"));
        }
        diagnosticLimit = impl_->config.maxDiagnosticBytes;
        impl_->shutdownNow();
        return {};
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax shutdown failure", StopReason::runtime_fault));
    }
}

Result<ModuleHandle> Isolate::compile(std::string_view source, std::string_view chunkName) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::compilation));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (source.size() > runtime->config.maxSourceBytes) {
            return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::compilation,
                                                     "Luax source byte limit exceeded"));
        }
        if (chunkName.empty() || chunkName.size() > runtime->config.maxChunkNameBytes) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::compilation,
                                                     "Luax chunk name is empty or exceeds its byte limit"));
        }

        detail::IsolateState& isolate = *isolateSlot->state;
        std::size_t moduleSlot = isolate.modules.size();
        for (std::size_t index = 0; index < isolate.modules.size(); ++index) {
            if (isolate.modules[index].initializer == nullptr && isolate.modules[index].generation != 0) {
                moduleSlot = index;
                break;
            }
        }
        if (moduleSlot == isolate.modules.size()) {
            if (isolate.modules.size() >= runtime->config.maxModulesPerIsolate) {
                return std::unexpected(
                    detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading, "Luax module capacity exceeded"));
            }
            isolate.modules.emplace_back();
        }

        Lua::RuntimeServices services = isolate.context.services();
        Lua::Parser parser(std::string(source), services);
        auto parsed = parser.parse();
        if (!parsed) {
            const Lua::ParseError& error = parsed.error();
            SourceLocation location{detail::boundedMessage(chunkName, runtime->config.maxDiagnosticBytes),
                                    error.getLine() > 0 ? static_cast<std::uint32_t>(error.getLine()) : 0,
                                    error.getColumn() > 0 ? static_cast<std::uint32_t>(error.getColumn()) : 0};
            return std::unexpected(
                Error(ErrorCode::syntax_error, ErrorPhase::compilation,
                      detail::boundedMessage(error.what(), runtime->config.maxDiagnosticBytes), StopReason::none,
                      detail::boundedMessage(chunkName, runtime->config.maxDiagnosticBytes), std::move(location)));
        }

        Lua::CodeGenerator codegen(services);
        auto generated = codegen.tryGenerate(*parsed, chunkName);
        if (!generated) {
            return std::unexpected(
                Error(ErrorCode::code_generation_error, ErrorPhase::compilation,
                      detail::boundedMessage(generated.error().what(), runtime->config.maxDiagnosticBytes),
                      StopReason::none, detail::boundedMessage(chunkName, runtime->config.maxDiagnosticBytes)));
        }

        const Lua::LanguageProfile expectedProfile = isolate.context.globalState().getLanguageProfile();
        if (!Lua::isKnownLanguageProfile((*generated)->getLanguageProfile()) ||
            (*generated)->getLanguageProfile() != expectedProfile) {
            return std::unexpected(detail::makeError(ErrorCode::code_generation_error, ErrorPhase::compilation,
                                                     "Luax compiler produced a mismatched language profile"));
        }
        if (const auto verified = Lua::BytecodeVerifier::verify(**generated); !verified) {
            return std::unexpected(
                detail::makeError(ErrorCode::code_generation_error, ErrorPhase::compilation,
                                  detail::boundedMessage(verified.error(), runtime->config.maxDiagnosticBytes)));
        }

        Lua::Function* function = isolate.context.gc().createRoot<Lua::Function>(*generated);
        try {
            Lua::Table* environment = isolate.context.gc().create<Lua::Table>();
            function->setEnv(environment);
            Lua::installProductStandardLibraries(*isolate.state, *environment);
            for (Lua::u8 index = 0; index < (*generated)->getNumUpvalues(); ++index) {
                function->addUpvalue(isolate.context.gc().create<Lua::Upvalue>(Lua::Value()));
            }

            detail::ModuleSlot& module = isolate.modules[moduleSlot];
            module.initializer = function;
            module.environment = environment;
        } catch (...) {
            isolate.context.gc().removeRoot(function);
            throw;
        }

        detail::ModuleSlot& module = isolate.modules[moduleSlot];
        return ModuleHandle(runtimeIdentity_, slot_, generation_, static_cast<std::uint32_t>(moduleSlot),
                            module.generation);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::compilation,
                                                 "Luax compilation allocation failed", StopReason::memory_limit));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::compilation,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::compilation,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::compilation,
                                                 "Unknown Luax compilation failure", StopReason::runtime_fault));
    }
}

Result<FunctionHandle> Isolate::findFunction(ModuleHandle module, std::string_view name) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }
        if (name.empty() || name.size() > runtime->config.maxExportNameBytes) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax export name is empty or exceeds its byte limit"));
        }

        Lua::GCString* key = isolateSlot->state->context.strings().intern(name);
        const Lua::Value value = moduleSlot->environment->get(Lua::Value(key));
        if (!value.isFunction() || value.asFunction() == nullptr) {
            return std::unexpected(
                Error(ErrorCode::symbol_not_found, ErrorPhase::loading,
                      detail::boundedMessage("Luax module export is not a function", diagnosticLimit), StopReason::none,
                      detail::boundedMessage(name, diagnosticLimit)));
        }
        Lua::Function* function = value.asFunction();

        for (std::size_t index = 0; index < moduleSlot->functions.size(); ++index) {
            const detail::ModuleSlot::FunctionSlot& existing = moduleSlot->functions[index];
            if (existing.function == function) {
                return FunctionHandle(runtimeIdentity_, slot_, generation_, module.moduleSlot_,
                                      module.moduleGeneration_, static_cast<std::uint32_t>(index), existing.generation);
            }
        }

        std::size_t functionSlot = moduleSlot->functions.size();
        for (std::size_t index = 0; index < moduleSlot->functions.size(); ++index) {
            if (moduleSlot->functions[index].function == nullptr && moduleSlot->functions[index].generation != 0) {
                functionSlot = index;
                break;
            }
        }
        if (functionSlot == moduleSlot->functions.size()) {
            if (moduleSlot->functions.size() >= runtime->config.maxFunctionsPerModule) {
                return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                         "Luax function handle capacity exceeded"));
            }
            moduleSlot->functions.emplace_back();
        }

        isolateSlot->state->context.gc().addRoot(function);
        detail::ModuleSlot::FunctionSlot& stored = moduleSlot->functions[functionSlot];
        stored.function = function;
        return FunctionHandle(runtimeIdentity_, slot_, generation_, module.moduleSlot_, module.moduleGeneration_,
                              static_cast<std::uint32_t>(functionSlot), stored.generation);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                 "Luax function lookup allocation failed", StopReason::memory_limit));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax function lookup failure", StopReason::runtime_fault));
    }
}

Result<FunctionHandle> Isolate::registerHostFunction(ModuleHandle module, std::string_view name,
                                                     HostFunction function) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }
        if (name.empty() || name.size() > runtime->config.maxExportNameBytes) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host function name is empty or exceeds its byte limit"));
        }
        if (!function) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host function callback is empty"));
        }

        Lua::GCString* key = isolateSlot->state->context.strings().intern(name);
        if (!moduleSlot->environment->get(Lua::Value(key)).isNil()) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::loading, "Luax module binding already exists"));
        }

        std::size_t functionSlot = moduleSlot->functions.size();
        for (std::size_t index = 0; index < moduleSlot->functions.size(); ++index) {
            if (moduleSlot->functions[index].function == nullptr && moduleSlot->functions[index].generation != 0) {
                functionSlot = index;
                break;
            }
        }
        if (functionSlot == moduleSlot->functions.size()) {
            if (moduleSlot->functions.size() >= runtime->config.maxFunctionsPerModule) {
                return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                         "Luax function handle capacity exceeded"));
            }
            moduleSlot->functions.emplace_back();
        }

        const detail::HostFunctionLimits limits{
            runtime->config.maxArguments,         runtime->config.maxArgumentStringBytes, runtime->config.maxResults,
            runtime->config.maxResultStringBytes, runtime->config.maxDiagnosticBytes,
        };
        std::weak_ptr<detail::RuntimeControl> weakControl = control_;
        detail::HostFunctionAccess::bind(
            function, std::string(name), limits,
            [weakControl](bool active) noexcept {
                if (const std::shared_ptr<detail::RuntimeControl> control = weakControl.lock()) {
                    control->hostCallbackActive = active;
                }
            },
            [runtime](TypeTag type, std::uint64_t bits) {
                const TaggedScalarType* registered = detail::findRegisteredTaggedScalar(runtime->config, type);
                return registered != nullptr && detail::fitsTaggedScalarWidth(*registered, bits);
            });

        Lua::Function* host = isolateSlot->state->context.gc().createRoot<Lua::Function>(std::move(function));
        try {
            host->setEnv(moduleSlot->environment);
            moduleSlot->environment->set(Lua::Value(key), Lua::Value(host));
        } catch (...) {
            isolateSlot->state->context.gc().removeRoot(host);
            throw;
        }

        detail::ModuleSlot::FunctionSlot& stored = moduleSlot->functions[functionSlot];
        stored.function = host;
        return FunctionHandle(runtimeIdentity_, slot_, generation_, module.moduleSlot_, module.moduleGeneration_,
                              static_cast<std::uint32_t>(functionSlot), stored.generation);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                 "Luax Host function registration allocation failed",
                                                 StopReason::memory_limit));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax Host function registration failure",
                                                 StopReason::runtime_fault));
    }
}

Result<CallResult> Isolate::call(ModuleHandle module, std::span<const ValueView> arguments) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }

        detail::IsolateState& isolate = *isolateSlot->state;
        detail::ModuleSlot* moduleSlot = detail::findModule(isolate, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }

        return detail::executeFunction(isolate, moduleSlot->initializer, arguments, runtime->config);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax call allocation failed", StopReason::memory_limit));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::memory_limit));
    } catch (const Lua::RuntimeError& error) {
        return std::unexpected(detail::makeError(ErrorCode::runtime_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax execution failure", StopReason::runtime_fault));
    }
}

Result<CallResult> Isolate::call(FunctionHandle function, std::span<const ValueView> arguments) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (function.runtimeIdentity_ != runtimeIdentity_ || function.isolateSlot_ != slot_ ||
            function.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleFunctionError());
        }

        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, function.moduleSlot_, function.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleFunctionError());
        }
        detail::ModuleSlot::FunctionSlot* functionSlot =
            detail::findFunction(*moduleSlot, function.functionSlot_, function.functionGeneration_);
        if (functionSlot == nullptr) {
            return std::unexpected(detail::staleFunctionError());
        }

        return detail::executeFunction(*isolateSlot->state, functionSlot->function, arguments, runtime->config);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax call allocation failed", StopReason::memory_limit));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::memory_limit));
    } catch (const Lua::RuntimeError& error) {
        return std::unexpected(detail::makeError(ErrorCode::runtime_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax execution failure", StopReason::runtime_fault));
    }
}

Status Isolate::unload(ModuleHandle module) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }
        for (detail::ModuleSlot::FunctionSlot& function : moduleSlot->functions) {
            if (function.function != nullptr) {
                isolateSlot->state->context.gc().removeRoot(function.function);
                function.function = nullptr;
                function.generation = detail::nextGeneration(function.generation);
            }
        }
        isolateSlot->state->context.gc().removeRoot(moduleSlot->initializer);
        moduleSlot->initializer = nullptr;
        moduleSlot->environment = nullptr;
        moduleSlot->generation = detail::nextGeneration(moduleSlot->generation);
        return {};
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax module unload failure", StopReason::runtime_fault));
    }
}

Status Isolate::close() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->hostCallbackActive) {
            return std::unexpected(detail::hostReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        isolateSlot->state->clear();
        isolateSlot->state.reset();
        isolateSlot->generation = detail::nextGeneration(isolateSlot->generation);
        return {};
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax isolate close failure", StopReason::runtime_fault));
    }
}

} // namespace luax
