#include <luax/Runtime.hpp>

#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax Host namespace contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

void requireCode(const luax::Status& status, luax::ErrorCode code, const std::string& message) {
    require(!status && status.error().code() == code, message);
}

luax::FunctionHandle find(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), std::string(name) + " lookup");
    return *function;
}

luax::HostFunction echoFunction(luax::TypeTag playerType, std::string name) {
    luax::HostFunctionDescriptor descriptor;
    descriptor.name = std::move(name);
    descriptor.compatibilityIdentity = 101;
    descriptor.signatures.push_back({
        .arguments = {{luax::HostValueShapeKind::tagged_scalar, playerType, false}},
        .results = {{luax::HostValueShapeKind::tagged_scalar, playerType, false}},
    });
    return luax::HostFunction(
        std::move(descriptor),
        [](luax::HostCallContext&, std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
            require(arguments.size() == 1 && arguments.front().taggedScalarIf() != nullptr,
                    "echo receives one tagged scalar");
            return luax::HostStep::completed(
                {luax::OwnedValue::taggedScalar(*arguments.front().taggedScalarIf())});
        });
}

luax::HostFunction awaitFunction(luax::TypeTag playerType) {
    luax::HostFunctionDescriptor descriptor;
    descriptor.name = "rpc.await";
    descriptor.compatibilityIdentity = 102;
    descriptor.signatures.push_back({
        .arguments = {{luax::HostValueShapeKind::tagged_scalar, playerType, false}},
        .results = {{luax::HostValueShapeKind::tagged_scalar, playerType, false},
                    {luax::HostValueShapeKind::string, {}, false},
                    {luax::HostValueShapeKind::integer, {}, false}},
        .resultMode = luax::HostFunctionResultMode::structured_async,
    });
    return luax::HostFunction(
        std::move(descriptor),
        [](luax::HostCallContext&, std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
            require(arguments.size() == 1 && arguments.front().taggedScalarIf() != nullptr,
                    "await receives one tagged scalar");
            return luax::HostStep::suspended({
                .request = luax::RpcAwait{
                    "profile", "read", luax::TransferValue::taggedScalar(*arguments.front().taggedScalarIf())},
                .retainedBytes = 7,
            });
        });
}

class RegistrationFaultResource final : public std::pmr::memory_resource {
public:
    void arm(std::size_t allocation) noexcept { calls_ = 0; failAt_ = allocation; }
    std::size_t calls() const noexcept { return calls_; }
    std::size_t liveBytes() const noexcept { return bytes_; }
private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (++calls_ == failAt_) throw std::bad_alloc();
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        bytes_ += bytes;
        return result;
    }
    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        bytes_ -= bytes;
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
    std::size_t calls_ = 0, failAt_ = 0, bytes_ = 0;
};

enum class RegistrationKind { function, nameSpace, hostClass };

enum class DescriptorBinding { function, nameSpace, factory, method, readonlyField, property, setter };
enum class DescriptorCase {
    completed,
    structuredAsync,
    zeroNativeWork,
    invalidResultMode,
    tooManyArguments,
    tooManyResults,
    unregisteredArgument,
    unregisteredResult,
    differentName,
};

luax::Status registerDescriptor(const luax::Isolate& isolate, luax::ModuleHandle module, DescriptorBinding binding,
                                DescriptorCase testCase, const luax::RuntimeConfig& config) {
    constexpr luax::TypeTag type{0x56414c49U, 1};
    const luax::HostValueShape object{luax::HostValueShapeKind::object_handle, type, false};
    const luax::HostValueShape integer{luax::HostValueShapeKind::integer, {}, false};
    const luax::HostValueShape unknown{luax::HostValueShapeKind::tagged_scalar, {0x554e4b4eU, 1}, false};
    const bool classMember = binding != DescriptorBinding::function && binding != DescriptorBinding::nameSpace;
    const auto function = [&](luax::HostFunctionSignature signature, bool underTest) {
        luax::HostFunctionDescriptor descriptor;
        // 类描述符会重新绑定；直接和命名空间描述符可指定其精确绑定名称。
        descriptor.name = classMember                              ? "member-local-name"
                          : binding == DescriptorBinding::function ? "Binding"
                                                                   : "Binding.member";
        if (underTest) {
            switch (testCase) {
            case DescriptorCase::completed:
                break;
            case DescriptorCase::structuredAsync:
                signature.resultMode = luax::HostFunctionResultMode::structured_async;
                break;
            case DescriptorCase::zeroNativeWork:
                descriptor.baseNativeWork = 0;
                break;
            case DescriptorCase::invalidResultMode:
                signature.resultMode = static_cast<luax::HostFunctionResultMode>(255);
                break;
            case DescriptorCase::tooManyArguments:
                signature.arguments.resize(config.maxArguments + 1);
                break;
            case DescriptorCase::tooManyResults:
                signature.results.resize(config.maxResults + 1);
                break;
            case DescriptorCase::unregisteredArgument:
                signature.arguments.push_back(unknown);
                break;
            case DescriptorCase::unregisteredResult:
                signature.results.push_back(unknown);
                break;
            case DescriptorCase::differentName:
                descriptor.name = "different-binding-name";
                break;
            }
        }
        descriptor.signatures.push_back(std::move(signature));
        return luax::HostFunction(
            std::move(descriptor),
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::completed();
            });
    };
    if (binding == DescriptorBinding::function) {
        auto result = isolate.registerHostFunction(module, "Binding", function({{}, {integer}}, true));
        if (!result)
            return std::unexpected(std::move(result).error());
        return {};
    }
    if (binding == DescriptorBinding::nameSpace) {
        luax::HostNamespace ns("Binding");
        ns.add(luax::HostNamespaceEntry::function("member", function({{}, {integer}}, true)));
        return isolate.registerHostNamespace(module, std::move(ns));
    }
    luax::HostClass cls({"Binding", type, 1, 1, 1, 1});
    if (binding == DescriptorBinding::factory) {
        cls.add({"member", luax::HostClassMemberKind::factory, function({{}, {object}}, true)});
    } else if (binding == DescriptorBinding::method || binding == DescriptorBinding::readonlyField) {
        const auto kind = binding == DescriptorBinding::method ? luax::HostClassMemberKind::method
                                                               : luax::HostClassMemberKind::readonly_field;
        cls.add({"member", kind, function({{object}, {integer}}, true)});
    } else {
        cls.add({"member", luax::HostClassMemberKind::property,
                 function({{object}, {integer}}, binding == DescriptorBinding::property),
                 function({{object, integer}, {}}, binding == DescriptorBinding::setter)});
    }
    return isolate.registerHostClass(module, std::move(cls));
}

void descriptorValidationParity() {
    const std::array bindings{
        std::pair{DescriptorBinding::function, "function"},
        std::pair{DescriptorBinding::nameSpace, "namespace"},
        std::pair{DescriptorBinding::factory, "factory"},
        std::pair{DescriptorBinding::method, "method"},
        std::pair{DescriptorBinding::readonlyField, "readonly field"},
        std::pair{DescriptorBinding::property, "property getter"},
        std::pair{DescriptorBinding::setter, "setter"},
    };
    const std::array cases{
        std::pair{DescriptorCase::completed, "completed"},
        std::pair{DescriptorCase::structuredAsync, "structured async"},
        std::pair{DescriptorCase::zeroNativeWork, "zero native work"},
        std::pair{DescriptorCase::invalidResultMode, "invalid result mode"},
        std::pair{DescriptorCase::tooManyArguments, "argument limit"},
        std::pair{DescriptorCase::tooManyResults, "result limit"},
        std::pair{DescriptorCase::unregisteredArgument, "unregistered argument"},
        std::pair{DescriptorCase::unregisteredResult, "unregistered result"},
        std::pair{DescriptorCase::differentName, "different descriptor name"},
    };
    std::size_t unexpectedAcceptances = 0;
    for (const auto& [binding, bindingName] : bindings) {
        for (const auto& [testCase, caseName] : cases) {
            const std::string context = std::string(bindingName) + " / " + caseName;
            luax::RuntimeConfig config;
            config.maxArguments = 4;
            config.maxResults = 4;
            auto runtime = luax::Runtime::create(config);
            require(runtime.has_value(), context + " Runtime creation");
            auto isolate = (*runtime)->createIsolate();
            require(isolate.has_value(), context + " Isolate creation");
            auto module = isolate->compile("function visible() return Binding ~= nil end; return true",
                                           "=(descriptor-validation)");
            require(module && isolate->call(*module), context + " module initialization");
            const auto visible = find(*isolate, *module, "visible");
            const auto before = isolate->metricsSnapshot();
            require(before.has_value(), context + " metrics before registration");
            auto result = registerDescriptor(*isolate, *module, binding, testCase, config);
            const bool classMember = binding != DescriptorBinding::function && binding != DescriptorBinding::nameSpace;
            const bool shouldAccept = testCase == DescriptorCase::completed ||
                                      testCase == DescriptorCase::structuredAsync ||
                                      (testCase == DescriptorCase::differentName && classMember);
            if (shouldAccept) {
                require(result.has_value(), context + " valid descriptor accepted");
            } else if (result) {
                ++unexpectedAcceptances;
                std::cerr << "Invalid descriptor accepted: " << context << '\n';
            } else {
                require(result.error().code() == luax::ErrorCode::invalid_argument &&
                            result.error().phase() == luax::ErrorPhase::loading,
                        context + " rejection classification");
                const auto after = isolate->metricsSnapshot();
                require(after && after->host.descriptorBytes == before->host.descriptorBytes,
                        context + " rejection leaves descriptor accounting unchanged");
                auto unpublished = isolate->call(visible);
                require(unpublished && !*unpublished->values.front().booleanIf(),
                        context + " rejection leaves no binding");
                require(registerDescriptor(*isolate, *module, binding, DescriptorCase::completed, config).has_value(),
                        context + " same binding can be registered after rejection");
            }
            require(isolate->unload(*module).has_value(), context + " module unload");
            require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), context + " shutdown");
        }
    }
    require(unexpectedAcceptances == 0, "all registration paths enforce the shared descriptor constraints");
}

luax::Status registerAtomic(const luax::Isolate& isolate, luax::ModuleHandle module, RegistrationKind kind,
                            const std::shared_ptr<int>& lifetime) {
    constexpr luax::TypeTag type{0x41544f4dU, 1};
    const luax::HostValueShape objectShape{luax::HostValueShapeKind::object_handle, type, false};
    const luax::HostValueShape integerShape{luax::HostValueShapeKind::integer, {}, false};
    const auto function = [&](luax::HostFunctionSignature signature = {}) {
        luax::HostFunctionDescriptor descriptor;
        descriptor.signatures.push_back(std::move(signature));
        return luax::HostFunction(std::move(descriptor),
            [lifetime](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::completed({luax::OwnedValue::integer(*lifetime)});
            });
    };
    if (kind == RegistrationKind::function) {
        auto result = isolate.registerHostFunction(module, "Atomic", function({{}, {integerShape}}));
        if (!result) return std::unexpected(std::move(result).error());
        return {};
    }
    if (kind == RegistrationKind::nameSpace) {
        luax::HostNamespace ns("Atomic");
        for (const char* name : {"one", "two", "three"}) {
            ns.add(luax::HostNamespaceEntry::function(name, function({{}, {integerShape}})));
        }
        ns.add(luax::HostNamespaceEntry::constant("label", luax::OwnedValue::string("atomic")));
        return isolate.registerHostNamespace(module, std::move(ns));
    }
    luax::HostClass cls({"Atomic", type, 1, 1, 1, 1});
    luax::HostFunctionDescriptor factoryDescriptor;
    factoryDescriptor.signatures.push_back({{}, {objectShape}});
    cls.add({"one", luax::HostClassMemberKind::factory,
             luax::HostFunction(std::move(factoryDescriptor),
                                [lifetime, type](luax::HostCallContext&,
                                                 std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                                    require(*lifetime == 42, "registered factory callback lifetime");
                                    return luax::HostStep::completed(
                                        {luax::OwnedValue::objectHandle({type, 0, 1, 1, 1, 1})});
                                })});
    cls.add({"two", luax::HostClassMemberKind::method, function({{objectShape}, {integerShape}})});
    luax::HostFunctionDescriptor setterDescriptor;
    setterDescriptor.signatures.push_back({{objectShape, integerShape}, {}});
    cls.add({"three", luax::HostClassMemberKind::property, function({{objectShape}, {integerShape}}),
        luax::HostFunction(std::move(setterDescriptor),
            [lifetime](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                require(*lifetime == 42, "registered setter callback lifetime");
                return luax::HostStep::completed();
            })});
    return isolate.registerHostClass(module, std::move(cls));
}

void allocationFailureTransactions() {
    for (auto kind : {RegistrationKind::function, RegistrationKind::nameSpace, RegistrationKind::hostClass}) {
        std::size_t allocations = 0;
        // 先测量成功路径，再在全新 Isolate 中逐一令上游分配失败。
        for (std::size_t failAt = 0; failAt <= allocations; ++failAt) {
            auto memory = std::make_shared<RegistrationFaultResource>();
            {
                luax::RuntimeConfig config;
                config.memoryResource = memory;
                auto runtime = luax::Runtime::create(config);
                require(runtime.has_value(), "transaction Runtime creation");
                auto isolate = (*runtime)->createIsolate();
                require(isolate.has_value(), "transaction Isolate creation");
                const char* source = kind == RegistrationKind::function
                    ? "function visible() return Atomic ~= nil end; function invoke() return Atomic() end; return true"
                    : "function visible() return Atomic ~= nil end; function invoke() return Atomic.one() end; return true";
                auto module = isolate->compile(source,
                                                "=(registration-transaction)");
                require(module && isolate->call(*module), "transaction module initialization");
                const auto visible = find(*isolate, *module, "visible");
                const auto before = isolate->metricsSnapshot();
                require(before.has_value(), "transaction metrics before registration");
                auto token = std::make_shared<int>(42);
                std::weak_ptr<int> lifetime = token;
                memory->arm(failAt);
                auto result = registerAtomic(*isolate, *module, kind, token);
                if (failAt == 0) allocations = memory->calls();
                memory->arm(0);
                token.reset();
                if (failAt != 0) {
                    requireCode(result, luax::ErrorCode::resource_limit, "allocation failure classification");
                    require(lifetime.expired(), "failed registration destroys every private callback");
                    auto after = isolate->metricsSnapshot();
                    require(after && after->host.descriptorBytes == before->host.descriptorBytes,
                            "failed registration commits no descriptor charge");
                    auto unpublished = isolate->call(visible);
                    require(unpublished && !*unpublished->values.front().booleanIf(), "no partial binding is visible");
                    token = std::make_shared<int>(42);
                    result = registerAtomic(*isolate, *module, kind, token);
                    lifetime = token;
                    token.reset();
                }
                require(result.has_value(), "same-name registration succeeds after rollback");
                auto bound = isolate->call(find(*isolate, *module, "invoke"));
                require(bound && bound->values.size() == 1, "committed binding is callable");
                if (kind == RegistrationKind::hostClass) {
                    require(bound->values.front().objectHandleIf() != nullptr, "committed class factory result");
                } else {
                    require(*bound->values.front().integerIf() == 42, "committed function result");
                }
                require(isolate->unload(*module).has_value(), "transaction module unload");
                require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), "transaction shutdown");
                require(lifetime.expired(), "shutdown destroys committed callbacks");
            }
            require(memory->liveBytes() == 0, "all registration resources released after shutdown");
        }
        require(allocations > 0, "transaction sweep covers actual allocation points");
    }
}

void moduleLifecycleCleanup() {
    enum class Teardown { unload, close, shutdown };
    constexpr std::array kinds{RegistrationKind::function, RegistrationKind::nameSpace, RegistrationKind::hostClass};
    constexpr luax::TypeTag type{0x41544f4dU, 1};
    for (const auto teardown : {Teardown::unload, Teardown::close, Teardown::shutdown}) {
        auto memory = std::make_shared<RegistrationFaultResource>();
        {
            luax::RuntimeConfig config;
            config.memoryResource = memory;
            auto runtime = luax::Runtime::create(config);
            require(runtime.has_value(), "lifecycle Runtime creation");
            auto isolate = (*runtime)->createIsolate();
            require(isolate.has_value(), "lifecycle Isolate creation");
            std::array<luax::ModuleHandle, kinds.size()> modules;
            std::array<luax::RetainedValueHandle, kinds.size()> retained;
            std::array<std::weak_ptr<int>, kinds.size()> lifetimes;
            for (std::size_t index = 0; index < kinds.size(); ++index) {
                auto module = isolate->compile("function keep(value) hold(value) end; return true",
                                                "=(module-lifecycle)");
                require(module.has_value(), "lifecycle module compilation");
                modules[index] = *module;
                auto token = std::make_shared<int>(42);
                lifetimes[index] = token;
                require(registerAtomic(*isolate, *module, kinds[index], token).has_value(),
                        "lifecycle Host binding registration");
                auto hold = isolate->registerHostFunction(*module, "hold", luax::HostFunction(
                    [&retained, index](luax::HostCallContext& context, std::span<const luax::ValueView> arguments)
                        -> luax::Result<luax::HostStep> {
                        auto handle = context.retainObject(arguments.front());
                        if (!handle) return std::unexpected(std::move(handle).error());
                        retained[index] = *handle;
                        return luax::HostStep::completed();
                    }));
                require(hold.has_value() && isolate->call(*module).has_value(), "lifecycle module initialization");
                const auto object = luax::OwnedValue::objectHandle({type, 0, 1, 1, 1, 1});
                const std::array arguments{object.view()};
                require(isolate->call(find(*isolate, *module, "keep"), arguments).has_value(),
                        "lifecycle retained object creation");
            }
            const auto active = isolate->metricsSnapshot();
            require(active && active->host.descriptorBytes > 0 && active->host.retainedValueCount == kinds.size(),
                    "lifecycle fixture holds every Host binding kind and retained object");

            if (teardown == Teardown::unload) {
                for (std::size_t index = 0; index < modules.size(); ++index) {
                    require(isolate->unload(modules[index]).has_value(), "lifecycle module unload");
                    auto stale = isolate->resolveRetained(retained[index]);
                    require(!stale && stale.error().code() == luax::ErrorCode::stale_handle,
                            "unload invalidates the module retained handle");
                }
                const auto released = isolate->metricsSnapshot();
                require(released && released->host.descriptorBytes == 0 && released->host.retainedValueCount == 0 &&
                            released->host.retainedValueBytes == 0 &&
                            released->host.retainedValueReleases == kinds.size(),
                        "unload reclaims all binding descriptors and retained identities");
                auto reused = isolate->compile("return true", "=(reused-module-lifecycle)");
                require(reused && registerAtomic(*isolate, *reused, RegistrationKind::hostClass,
                                                std::make_shared<int>(42)).has_value() &&
                            isolate->call(*reused).has_value(),
                        "unload releases the old class epoch and permits module-slot reuse");
                auto stale = isolate->call(modules.front());
                require(!stale && stale.error().code() == luax::ErrorCode::stale_handle,
                        "reused module slot preserves the old generation rejection");
            }
            if (teardown != Teardown::shutdown) {
                require(isolate->close().has_value(), "lifecycle isolate close");
            }
            require((*runtime)->shutdown().has_value(), "lifecycle Runtime shutdown");
            for (const auto& lifetime : lifetimes) {
                require(lifetime.expired(), "every lifecycle path destroys all committed callbacks");
            }
        }
        require(memory->liveBytes() == 0, "every lifecycle path releases all upstream allocation bytes");
    }
}

} // 命名空间

int main() {
    descriptorValidationParity();
    allocationFailureTransactions();
    moduleLifecycleCleanup();
    static_assert(!std::is_copy_constructible_v<luax::HostNamespace>);
    static_assert(std::is_nothrow_move_constructible_v<luax::HostNamespace>);

    constexpr luax::TypeTag playerType{0x504c4159U, 1};
    luax::RuntimeConfig config;
    config.taggedScalarTypes.push_back({playerType, "YanGame.PlayerId", 64});
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile(R"lua(
        function load(player_id) return db.load_player(player_id) end
        function load_async(player_id)
            local loaded_id, name, level = rpc.await(player_id)
            return loaded_id, name, level + 1
        end
        function constants()
            return Message.LoginRequest, Message.LoginResponse, Domain.MaxPlayer
        end
        function mutate_namespace() rpc.await = nil end
        function call_recovered(value) return recovered.echo(value) end
        return true
    )lua", "=(host-namespace)");
    require(module.has_value(), "module compilation");

    luax::HostNamespace message("Message");
    message.add(luax::HostNamespaceEntry::constant("LoginRequest", luax::OwnedValue::integer(1001)));
    message.add(luax::HostNamespaceEntry::constant("LoginResponse", luax::OwnedValue::integer(1002)));
    require(isolate->registerHostNamespace(*module, std::move(message)).has_value(),
            "message constants registration");

    luax::HostNamespace domain("Domain");
    domain.add(luax::HostNamespaceEntry::constant(
        "MaxPlayer", luax::OwnedValue::taggedScalar(playerType, 0xffff'ffff'ffff'ffffULL)));
    require(isolate->registerHostNamespace(*module, std::move(domain)).has_value(),
            "tagged scalar constant registration");

    luax::HostNamespace database("db");
    database.add(luax::HostNamespaceEntry::function("load_player", echoFunction(playerType, "db.load_player")));
    require(isolate->registerHostNamespace(*module, std::move(database)).has_value(),
            "database namespace registration");

    luax::HostNamespace rpc("rpc");
    rpc.add(luax::HostNamespaceEntry::function("await", awaitFunction(playerType)));
    require(isolate->registerHostNamespace(*module, std::move(rpc)).has_value(),
            "RPC namespace registration");

    luax::HostNamespace duplicate("recovered");
    duplicate.add(luax::HostNamespaceEntry::constant("echo", luax::OwnedValue::integer(1)));
    duplicate.add(luax::HostNamespaceEntry::constant("echo", luax::OwnedValue::integer(2)));
    requireCode(isolate->registerHostNamespace(*module, std::move(duplicate)), luax::ErrorCode::invalid_argument,
                "duplicate entry rejects the whole namespace");
    luax::HostNamespace recovered("recovered");
    recovered.add(luax::HostNamespaceEntry::function("echo", echoFunction(playerType, "recovered.echo")));
    require(isolate->registerHostNamespace(*module, std::move(recovered)).has_value(),
            "failed namespace leaves no partial publication");

    require(isolate->call(*module).has_value(), "module initialization");
    const luax::OwnedValue player = luax::OwnedValue::taggedScalar(playerType, 0xfedc'ba98'7654'3210ULL);
    const std::array arguments{player.view()};
    auto loaded = isolate->call(find(*isolate, *module, "load"), arguments);
    require(loaded && loaded->values.size() == 1 && loaded->values.front().taggedScalarIf() != nullptr &&
                *loaded->values.front().taggedScalarIf() == *player.taggedScalarIf(),
            "dotted Host function preserves full-width tagged scalar");

    auto step = isolate->dispatch(find(*isolate, *module, "load_async"), arguments);
    require(step.has_value(), "structured await dispatch");
    auto* suspended = std::get_if<luax::ExecutionSuspended>(&*step);
    require(suspended != nullptr, "dotted Host function suspends the VM");
    const auto* request = std::get_if<luax::RpcAwait>(&suspended->request);
    require(request != nullptr && request->service == "profile" && request->method == "read" &&
                request->payload.taggedScalarIf() != nullptr &&
                *request->payload.taggedScalarIf() == *player.taggedScalarIf(),
            "await request preserves canonical operation and tagged payload");
    const std::array completion{luax::TransferValue::taggedScalar(*player.taggedScalarIf()),
                                luax::TransferValue::string("Ada"), luax::TransferValue::integer(40)};
    auto resumed = isolate->resume(suspended->continuation, completion);
    require(resumed.has_value(), "structured await resume");
    auto* completed = std::get_if<luax::ExecutionCompleted>(&*resumed);
    require(completed != nullptr && completed->result.values.size() == 3 &&
                completed->result.values[0].taggedScalarIf() != nullptr &&
                *completed->result.values[0].taggedScalarIf() == *player.taggedScalarIf() &&
                completed->result.values[1].stringIf() != nullptr &&
                *completed->result.values[1].stringIf() == "Ada" &&
                completed->result.values[2].integerIf() != nullptr &&
                *completed->result.values[2].integerIf() == 41,
            "resumed namespace call completes the original frame");

    auto constants = isolate->call(find(*isolate, *module, "constants"));
    require(constants && constants->values.size() == 3 && constants->values[0].integerIf() != nullptr &&
                *constants->values[0].integerIf() == 1001 && constants->values[2].taggedScalarIf() != nullptr &&
                constants->values[2].taggedScalarIf()->bits == 0xffff'ffff'ffff'ffffULL,
            "readonly namespace constants retain exact value kinds");
    auto mutation = isolate->call(find(*isolate, *module, "mutate_namespace"));
    require(!mutation && mutation.error().code() == luax::ErrorCode::runtime_error,
            "namespace table rejects script mutation");
    auto recoveredCall = isolate->call(find(*isolate, *module, "call_recovered"), arguments);
    require(recoveredCall && recoveredCall->values.front().taggedScalarIf() != nullptr,
            "transactional retry publishes a usable namespace");

    require(isolate->unload(*module).has_value(), "module unload");
    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    return 0;
}
