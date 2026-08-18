#include <luax/Runtime.hpp>

#include "common/lua_error.hpp"
#include "compiler/codegen/codegen.hpp"
#include "compiler/parser/parser.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/upvalue.hpp"
#include "core/value.hpp"
#include "runtime/runtime_services.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm_constants.hpp"

#include <atomic>
#include <cstdint>
#include <limits>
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

struct ModuleSlot {
    std::uint32_t generation = 1;
    Lua::Function* function = nullptr;
};

class IsolateState {
public:
    IsolateState() : state(Lua::LuaState::create(context)) {}

    IsolateState(const IsolateState&) = delete;
    IsolateState& operator=(const IsolateState&) = delete;

    void clear() noexcept {
        if (state) {
            state->setTop(0);
        }
        for (ModuleSlot& module : modules) {
            if (module.function != nullptr) {
                context.gc().removeRoot(module.function);
                module.function = nullptr;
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
};

struct IsolateSlot {
    std::uint32_t generation = 1;
    std::unique_ptr<IsolateState> state;
};

} // namespace

class RuntimeImpl {
public:
    RuntimeImpl(RuntimeConfig value, std::uint64_t identityValue) : config(std::move(value)), identity(identityValue) {}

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
    constexpr std::size_t maxSourceBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxChunkNameBytes = 64 * 1024;
    constexpr std::size_t maxResults = 4096;
    constexpr std::size_t maxResultStringBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxDiagnosticBytes = 64 * 1024;

    if (config.maxIsolates == 0 || config.maxIsolates > maxIsolates || config.maxModulesPerIsolate == 0 ||
        config.maxModulesPerIsolate > maxModules || config.maxSourceBytes == 0 ||
        config.maxSourceBytes > maxSourceBytes || config.maxChunkNameBytes == 0 ||
        config.maxChunkNameBytes > maxChunkNameBytes || config.maxResults == 0 || config.maxResults > maxResults ||
        config.maxResultStringBytes == 0 || config.maxResultStringBytes > maxResultStringBytes ||
        config.maxDiagnosticBytes == 0 || config.maxDiagnosticBytes > maxDiagnosticBytes) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig contains a zero or unsupported bound");
    }
    return std::nullopt;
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
    if (module.function == nullptr || module.generation != generation) {
        return nullptr;
    }
    return &module;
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
    if (value.isString() && value.asString() != nullptr) {
        const std::string_view data = value.asString()->view();
        if (data.size() > config.maxResultStringBytes - stringBytes) {
            return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                             "Luax result string budget exceeded", StopReason::memory_limit));
        }
        stringBytes += data.size();
        return OwnedValue::string(std::string(data));
    }
    return std::unexpected(makeError(ErrorCode::unsupported_value, ErrorPhase::execution,
                                     "M1 can detach only nil, boolean, number, and string results"));
}

} // namespace

struct RuntimeControl {
    std::mutex mutex;
    std::thread::id owner;
    RuntimeImpl* runtime = nullptr;
    std::uint64_t identity = 0;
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
        isolate.state = std::make_unique<detail::IsolateState>();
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
            if (isolate.modules[index].function == nullptr && isolate.modules[index].generation != 0) {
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

        Lua::Function* function = isolate.context.gc().createRoot<Lua::Function>(*generated);
        try {
            function->setEnv(isolate.state->getGlobalTable());
            for (Lua::u8 index = 0; index < (*generated)->getNumUpvalues(); ++index) {
                function->addUpvalue(isolate.context.gc().create<Lua::Upvalue>(Lua::Value()));
            }
        } catch (...) {
            isolate.context.gc().removeRoot(function);
            throw;
        }

        detail::ModuleSlot& module = isolate.modules[moduleSlot];
        module.function = function;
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

Result<CallResult> Isolate::call(ModuleHandle module) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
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

        isolate.state->setTop(0);
        detail::StackReset reset{isolate.state.get()};
        isolate.state->pushFunction(moduleSlot->function);
        const Lua::i32 status = isolate.state->pcall(0, Lua::MULTRET, 0);
        if (status != Lua::LUA_OK) {
            const StopReason stopReason =
                status == Lua::LUA_ERRMEM ? StopReason::memory_limit : StopReason::runtime_fault;
            const ErrorCode code = status == Lua::LUA_ERRMEM ? ErrorCode::resource_limit : ErrorCode::runtime_error;
            return std::unexpected(
                Error(code, ErrorPhase::execution,
                      detail::runtimeErrorMessage(*isolate.state, runtime->config.maxDiagnosticBytes), stopReason));
        }

        const Lua::i32 resultCount = isolate.state->getTop();
        if (resultCount < 0 || static_cast<std::size_t>(resultCount) > runtime->config.maxResults) {
            return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                     "Luax result count limit exceeded"));
        }

        CallResult result;
        result.values.reserve(static_cast<std::size_t>(resultCount));
        std::size_t stringBytes = 0;
        for (Lua::i32 index = 1; index <= resultCount; ++index) {
            auto detached = detail::detachValue(isolate.state->at(index), stringBytes, runtime->config);
            if (!detached) {
                return std::unexpected(std::move(detached.error()));
            }
            result.values.push_back(std::move(*detached));
        }
        return result;
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax result allocation failed", StopReason::memory_limit));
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
        isolateSlot->state->context.gc().removeRoot(moduleSlot->function);
        moduleSlot->function = nullptr;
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
